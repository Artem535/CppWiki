#include "mail/ews_calendar_sync.h"

#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QString>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "calendar/calendar_service.h"
#include "document/calendar_entities_schema.h"
#include "mail/ews_transport.h"
#include "plugins/api/services.h"
#include "storage/document_access.h"
#include "storage/file_document_repository.h"

namespace {

namespace calendar = cppwiki::calendar;
namespace document = cppwiki::document;
namespace mail = cppwiki::mail;
namespace plugins = cppwiki::plugins;
namespace storage = cppwiki::storage;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto SoapEnvelope(const QByteArray& inner) -> QByteArray {
  return QByteArrayLiteral(
             "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
             "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\">"
             "<s:Body>") +
         inner + QByteArrayLiteral("</s:Body></s:Envelope>");
}

struct StubCalendarItem {
  std::string id;
  std::string change_key = "ck-1";
  std::string subject;
  std::string body;
  std::string start;
  std::string end;
  std::string sensitivity = "Normal";
  std::string attendee_email;
  std::string attendee_name;
  std::string recurrence_xml;
};

auto CalendarItemXml(const StubCalendarItem& item) -> QByteArray {
  QByteArray attendee;
  if (!item.attendee_email.empty()) {
    attendee = QByteArrayLiteral(
                   "<t:RequiredAttendees><t:Attendee><t:Mailbox>"
                   "<t:EmailAddress>") +
               item.attendee_email.c_str() + QByteArrayLiteral("</t:EmailAddress><t:Name>") +
               item.attendee_name.c_str() +
               QByteArrayLiteral(
                   "</t:Name></t:Mailbox></t:Attendee>"
                   "</t:RequiredAttendees>");
  }
  return QByteArrayLiteral("<t:CalendarItem><t:ItemId Id=\"") + item.id.c_str() +
         QByteArrayLiteral("\" ChangeKey=\"") + item.change_key.c_str() +
         QByteArrayLiteral("\"/><t:Subject>") + item.subject.c_str() +
         QByteArrayLiteral("</t:Subject><t:Body BodyType=\"Text\">") + item.body.c_str() +
         QByteArrayLiteral("</t:Body><t:Sensitivity>") + item.sensitivity.c_str() +
         QByteArrayLiteral("</t:Sensitivity><t:Start>") + item.start.c_str() +
         QByteArrayLiteral("</t:Start><t:End>") + item.end.c_str() +
         QByteArrayLiteral("</t:End><t:IsAllDayEvent>false</t:IsAllDayEvent>") + attendee +
         item.recurrence_xml.c_str() + QByteArrayLiteral("</t:CalendarItem>");
}

struct StubChangeSet {
  std::string sync_state;
  std::vector<std::string> created;
  std::vector<std::string> updated;
  std::vector<std::string> deleted;
};

class EwsCalendarStub final {
 public:
  EwsCalendarStub() {
    server_.listen(QHostAddress::LocalHost, 0);
    QObject::connect(&server_, &QTcpServer::newConnection, &server_, [this] {
      while (auto* socket = server_.nextPendingConnection()) {
        auto buffer = std::make_shared<QByteArray>();
        QObject::connect(socket, &QTcpSocket::readyRead, &server_, [this, socket, buffer] {
          buffer->append(socket->readAll());
          const auto header_end = buffer->indexOf("\r\n\r\n");
          if (header_end < 0) {
            return;
          }
          int content_length = -1;
          for (const auto& line : buffer->left(header_end).split('\n')) {
            const auto lower = line.trimmed().toLower();
            if (lower.startsWith("content-length:")) {
              content_length = lower.mid(static_cast<int>(std::string("content-length:").size()))
                                   .trimmed()
                                   .toInt();
            }
          }
          if (content_length < 0 || buffer->size() < header_end + 4 + content_length) {
            return;
          }
          const auto body = buffer->mid(header_end + 4, content_length);
          const auto response = Handle(body);
          const auto http = QByteArrayLiteral(
                                "HTTP/1.1 200 OK\r\n"
                                "Content-Type: text/xml; charset=utf-8\r\n"
                                "Connection: close\r\n"
                                "Content-Length: ") +
                            QByteArray::number(response.size()) + QByteArrayLiteral("\r\n\r\n") +
                            response;
          socket->write(http);
          socket->flush();
          socket->disconnectFromHost();
        });
        QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
      }
    });
  }

  [[nodiscard]] auto Url() const -> std::string {
    return std::string("http://127.0.0.1:") + std::to_string(server_.serverPort()) +
           "/EWS/Exchange.asmx";
  }

  void AddItem(StubCalendarItem item) {
    items_[item.id] = std::move(item);
  }

  void SetItem(StubCalendarItem item) {
    items_[item.id] = std::move(item);
  }

  void RemoveItem(const std::string& id) {
    items_.erase(id);
  }

  void SetChanges(std::vector<StubChangeSet> changes) {
    changes_ = std::move(changes);
    next_change_ = 0;
  }

  void SetFailGetItem(bool fail) {
    fail_get_item_ = fail;
  }

  [[nodiscard]] auto SyncCallCount() const -> int {
    return sync_calls_;
  }

 private:
  auto Handle(const QByteArray& body) -> QByteArray {
    const auto to_xml = [](const std::vector<std::string>& ids, const char* tag) {
      QByteArray xml;
      for (const auto& id : ids) {
        xml += QByteArrayLiteral("<t:") + tag + QByteArrayLiteral(">");
        if (std::string(tag) == "Delete") {
          xml += QByteArrayLiteral("<t:ItemId Id=\"") + id.c_str() +
                 QByteArrayLiteral("\" ChangeKey=\"ck\"/>");
        } else {
          xml += QByteArrayLiteral("<t:Message><t:ItemId Id=\"") + id.c_str() +
                 QByteArrayLiteral("\" ChangeKey=\"ck\"/></t:Message>");
        }
        xml += QByteArrayLiteral("</t:") + tag + QByteArrayLiteral(">");
      }
      return xml;
    };
    if (body.contains("SyncFolderItems")) {
      const auto index = static_cast<std::size_t>(next_change_);
      ++next_change_;
      ++sync_calls_;
      StubChangeSet change;
      if (index < changes_.size()) {
        change = changes_[index];
      } else {
        change.sync_state = "state-end";
      }
      QByteArray changes;
      if (!change.created.empty()) {
        changes += to_xml(change.created, "Create");
      }
      if (!change.updated.empty()) {
        changes += to_xml(change.updated, "Update");
      }
      if (!change.deleted.empty()) {
        changes += to_xml(change.deleted, "Delete");
      }
      return SoapEnvelope(
          QByteArrayLiteral(
              "<m:SyncFolderItemsResponse"
              " xmlns:m=\"http://schemas.microsoft.com/exchange/services/2006/messages\""
              " xmlns:t=\"http://schemas.microsoft.com/exchange/services/2006/types\">"
              "<m:ResponseMessages><m:SyncFolderItemsResponseMessage ResponseClass=\"Success\">"
              "<m:ResponseCode>NoError</m:ResponseCode><m:SyncState>") +
          change.sync_state.c_str() +
          QByteArrayLiteral("</m:SyncState><m:IncludesLastItemInRange>true"
                            "</m:IncludesLastItemInRange><m:Changes>") +
          changes +
          QByteArrayLiteral("</m:Changes></m:SyncFolderItemsResponseMessage></m:ResponseMessages>"
                            "</m:SyncFolderItemsResponse>"));
    }
    if (body.contains("GetItem")) {
      if (fail_get_item_) {
        return SoapEnvelope(
            QByteArrayLiteral("<s:Fault><faultcode>s:Client</faultcode>"
                              "<faultstring>get item failed</faultstring></s:Fault>"));
      }
      QByteArray items;
      const QRegularExpression expression(QStringLiteral("<t:ItemId[^>]*\\bId=\"([^\"]+)\""));
      auto matches = expression.globalMatch(QString::fromUtf8(body));
      while (matches.hasNext()) {
        const auto id = matches.next().captured(1).toStdString();
        const auto found = items_.find(id);
        if (found != items_.end()) {
          items += CalendarItemXml(found->second);
        }
      }
      return SoapEnvelope(
          QByteArrayLiteral(
              "<m:GetItemResponse"
              " xmlns:m=\"http://schemas.microsoft.com/exchange/services/2006/messages\""
              " xmlns:t=\"http://schemas.microsoft.com/exchange/services/2006/types\">"
              "<m:ResponseMessages><m:GetItemResponseMessage ResponseClass=\"Success\">"
              "<m:ResponseCode>NoError</m:ResponseCode><m:Items>") +
          items +
          QByteArrayLiteral("</m:Items></m:GetItemResponseMessage></m:ResponseMessages>"
                            "</m:GetItemResponse>"));
    }
    return SoapEnvelope(
        QByteArrayLiteral("<s:Fault><faultstring>unsupported</faultstring></s:Fault>"));
  }

  QTcpServer server_;
  std::map<std::string, StubCalendarItem> items_;
  std::vector<StubChangeSet> changes_;
  int next_change_ = 0;
  bool fail_get_item_ = false;
  std::atomic<int> sync_calls_{0};
};

auto MakeRepository(std::string_view name) -> std::shared_ptr<storage::FileDocumentRepository> {
  const auto directory = std::filesystem::temp_directory_path() / std::string(name);
  std::filesystem::remove_all(directory);
  return std::make_shared<storage::FileDocumentRepository>(
      storage::FileDocumentRepositoryOptions{.storage_directory = directory});
}

auto MakeStubItem(const std::string& id, const std::string& subject, const std::string& start,
                  const std::string& end) -> StubCalendarItem {
  StubCalendarItem item;
  item.id = id;
  item.subject = subject;
  item.body = "Body from Exchange";
  item.start = start;
  item.end = end;
  item.attendee_email = "alice@example.com";
  item.attendee_name = "Alice";
  return item;
}

auto RunSync(const mail::EwsCalendarSyncConfig& config, plugins::IDocumentAccess& access,
             std::string* error) -> std::optional<mail::EwsCalendarSyncResult> {
  std::atomic<bool> finished{false};
  std::optional<mail::EwsCalendarSyncResult> result;
  std::thread worker([&] {
    result = mail::SyncEwsCalendar(config, access, error);
    finished.store(true);
  });
  QCoreApplication* application = QCoreApplication::instance();
  QTimer poll;
  QObject::connect(&poll, &QTimer::timeout, application, [&] {
    if (finished.load()) {
      application->quit();
    }
  });
  QTimer::singleShot(10000, application, [&] {
    if (!finished.load()) {
      std::cerr << "FAIL: EWS calendar sync timed out\n";
      std::exit(EXIT_FAILURE);
    }
  });
  poll.start(5);
  application->exec();
  poll.stop();
  worker.join();
  return result;
}

void TestCalendarSyncCreateUpdateDelete() {
  const auto repository = MakeRepository("cppwiki-ews-calendar-sync-test");
  storage::RepositoryDocumentAccess access(repository);
  calendar::CalendarService calendar_service(access, "default");
  std::string error;

  document::ClientProfileDocument client;
  client.name = "Alice";
  client.email = "alice@example.com";
  Require(calendar_service.CreateClient(client, &error).has_value(),
          "the client should be created: " + error);

  EwsCalendarStub stub;
  stub.AddItem(MakeStubItem("ews-1", "First Exchange event", "2026-01-05T09:00:00Z",
                            "2026-01-05T10:00:00Z"));
  stub.SetChanges({{.sync_state = "state-1", .created = {"ews-1"}}});

  const auto data_dir = std::filesystem::temp_directory_path() / "cppwiki-ews-calendar-sync-data";
  std::filesystem::remove_all(data_dir);
  std::filesystem::create_directories(data_dir);

  mail::EwsConfig ews;
  ews.url = stub.Url();
  ews.domain = "EXAMPLE";
  ews.username = "user";
  ews.password = "password";
  ews.auth = "basic";
  ews.allowed_hosts = {"127.0.0.1"};
  mail::EwsCalendarSyncConfig config;
  config.ews = ews;
  config.workspace_id = "default";
  config.state_path = data_dir / "ews_calendar_state.json";

  std::atomic<bool> finished{false};
  bool success = false;
  std::optional<mail::EwsCalendarSyncResult> result;
  std::string sync_error;
  std::thread worker([&] {
    result = mail::SyncEwsCalendar(config, access, &sync_error);
    success = result.has_value();
    finished.store(true);
  });
  QCoreApplication* application = QCoreApplication::instance();
  QTimer poll;
  QObject::connect(&poll, &QTimer::timeout, application, [&] {
    if (finished.load()) {
      application->quit();
    }
  });
  QTimer::singleShot(10000, application, [&] {
    if (!finished.load()) {
      std::cerr << "FAIL: EWS calendar sync timed out\n";
      std::exit(EXIT_FAILURE);
    }
  });
  poll.start(5);
  application->exec();
  poll.stop();
  worker.join();
  Require(success, "the first Exchange calendar sync should succeed: " + sync_error);
  Require(result->imported == 1 && result->updated == 0 && result->removed == 0,
          "the first sync should import one event");

  auto events = calendar_service.LoadEvents(&error);
  Require(events.size() == 1 && events[0].document.title == "First Exchange event" &&
              events[0].document.participants.size() == 1 &&
              events[0].document.participants[0].id == calendar_service.LoadClients(&error)[0].id,
          "the Exchange event should be imported with its mapped client participant");

  // Update the remote item and run the next sync.
  stub.SetItem(MakeStubItem("ews-1", "Updated Exchange event", "2026-01-06T09:00:00Z",
                            "2026-01-06T10:00:00Z"));
  stub.SetChanges({{.sync_state = "state-2", .updated = {"ews-1"}}});
  finished = false;
  worker = std::thread([&] {
    result = mail::SyncEwsCalendar(config, access, &sync_error);
    success = result.has_value();
    finished.store(true);
  });
  poll.start(5);
  application->exec();
  poll.stop();
  worker.join();
  Require(success && result->updated == 1 && result->imported == 0,
          "the second sync should update exactly one event (error=" + sync_error +
              ", imported=" + std::to_string(result ? result->imported : 0) +
              ", updated=" + std::to_string(result ? result->updated : 0) +
              ", removed=" + std::to_string(result ? result->removed : 0) +
              ", skipped=" + std::to_string(result ? result->skipped : 0) +
              ", conflicts=" + std::to_string(result ? result->conflicts : 0) + ")");
  const auto updated = calendar_service.LoadEvents(&error);
  Require(updated.size() == 1 && updated[0].document.title == "Updated Exchange event" &&
              updated[0].content_version == 2,
          "the local event should be updated in place");
  const auto local_id = updated[0].id;

  // Delete the remote item and run the next sync.
  stub.RemoveItem("ews-1");
  stub.SetChanges({{.sync_state = "state-3", .deleted = {"ews-1"}}});
  finished = false;
  worker = std::thread([&] {
    result = mail::SyncEwsCalendar(config, access, &sync_error);
    success = result.has_value();
    finished.store(true);
  });
  poll.start(5);
  application->exec();
  poll.stop();
  worker.join();
  Require(success && result->removed == 1 && result->updated == 0,
          "the third sync should remove exactly one event");
  Require(calendar_service.LoadEvents(&error).empty(),
          "the deleted Exchange event should leave the live calendar view");
  const auto trashed = repository->LoadDocument(local_id);
  Require(
      trashed.document.has_value() && trashed.document->metadata.trashed_at.has_value() &&
          trashed.document->raw_snapshot_json.find("Updated Exchange event") != std::string::npos,
      "remote deletion should preserve the local event in trash");
}

void TestLocalEditConflictAndLocalDeletionRespected() {
  const auto repository = MakeRepository("cppwiki-ews-calendar-conflict-test");
  storage::RepositoryDocumentAccess access(repository);
  calendar::CalendarService calendar_service(access, "default");
  std::string error;

  EwsCalendarStub stub;
  stub.AddItem(
      MakeStubItem("ews-conflict", "Remote one", "2026-02-02T09:00:00Z", "2026-02-02T10:00:00Z"));
  stub.SetChanges({{.sync_state = "state-1", .created = {"ews-conflict"}}});
  const auto data_dir =
      std::filesystem::temp_directory_path() / "cppwiki-ews-calendar-conflict-data";
  std::filesystem::remove_all(data_dir);
  std::filesystem::create_directories(data_dir);
  mail::EwsConfig ews;
  ews.url = stub.Url();
  ews.username = "user";
  ews.password = "password";
  ews.auth = "basic";
  ews.allowed_hosts = {"127.0.0.1"};
  mail::EwsCalendarSyncConfig config;
  config.ews = ews;
  config.workspace_id = "default";
  config.state_path = data_dir / "ews_calendar_state.json";

  auto result = RunSync(config, access, &error);
  Require(result && result->imported == 1, "the initial item should be imported: " + error);
  auto events = calendar_service.LoadEvents(&error);
  Require(events.size() == 1, "one local event should exist after import");
  const auto local_id = events[0].id;
  auto edited = events[0].document;
  edited.title = "Local edit";
  Require(calendar_service.UpdateEvent(local_id, edited, calendar::EventEditScope::kWholeSeries, "",
                                       &error),
          "the local event should be editable: " + error);

  stub.SetItem(MakeStubItem("ews-conflict", "Remote update", "2026-02-03T09:00:00Z",
                            "2026-02-03T10:00:00Z"));
  stub.SetChanges({{.sync_state = "state-2", .updated = {"ews-conflict"}}});
  result = RunSync(config, access, &error);
  Require(result && result->updated == 0 && result->conflicts == 1,
          "a locally edited event should be reported as a conflict, not overwritten");
  events = calendar_service.LoadEvents(&error);
  Require(events.size() == 1 && events[0].document.title == "Local edit",
          "the locally edited event should keep its title");

  Require(
      calendar_service.DeleteEvent(local_id, calendar::EventEditScope::kWholeSeries, "", &error),
      "the local imported event should be deletable: " + error);
  stub.SetChanges({{.sync_state = "state-3", .updated = {"ews-conflict"}}});
  result = RunSync(config, access, &error);
  Require(result && result->imported == 0 && result->skipped == 1,
          "a locally deleted imported event should stay deleted while the remote item remains");
  Require(calendar_service.LoadEvents(&error).empty(),
          "a locally deleted imported event should not be recreated by an update");
}

void TestFailedFetchDoesNotAdvanceSyncState() {
  const auto repository = MakeRepository("cppwiki-ews-calendar-failed-fetch-test");
  storage::RepositoryDocumentAccess access(repository);
  calendar::CalendarService calendar_service(access, "default");
  std::string error;
  EwsCalendarStub stub;
  stub.AddItem(
      MakeStubItem("ews-fetch", "Fetch one", "2026-03-02T09:00:00Z", "2026-03-02T10:00:00Z"));
  stub.SetChanges({{.sync_state = "state-1", .created = {"ews-fetch"}}});
  const auto data_dir = std::filesystem::temp_directory_path() / "cppwiki-ews-calendar-fetch-data";
  std::filesystem::remove_all(data_dir);
  std::filesystem::create_directories(data_dir);
  mail::EwsConfig ews;
  ews.url = stub.Url();
  ews.username = "user";
  ews.password = "password";
  ews.auth = "basic";
  ews.allowed_hosts = {"127.0.0.1"};
  mail::EwsCalendarSyncConfig config;
  config.ews = ews;
  config.workspace_id = "default";
  config.state_path = data_dir / "ews_calendar_state.json";

  auto result = RunSync(config, access, &error);
  Require(result && result->imported == 1, "the first item should import: " + error);
  auto events = calendar_service.LoadEvents(&error);
  Require(events.size() == 1, "the first item should exist locally");

  stub.SetItem(
      MakeStubItem("ews-fetch", "Fetch updated", "2026-03-03T09:00:00Z", "2026-03-03T10:00:00Z"));
  stub.SetChanges({{.sync_state = "state-2", .updated = {"ews-fetch"}}});
  stub.SetFailGetItem(true);
  result = RunSync(config, access, &error);
  Require(!result, "a failed GetItem should fail the sync");
  QFile state_file(QString::fromStdString(config.state_path.string()));
  Require(state_file.open(QIODevice::ReadOnly), "the sync state file should exist");
  const auto state = QJsonDocument::fromJson(state_file.readAll()).object();
  Require(state.value(QStringLiteral("sync_state")).toString() == QStringLiteral("state-1"),
          "a failed GetItem must not advance the sync cursor");
  events = calendar_service.LoadEvents(&error);
  Require(events.size() == 1 && events[0].document.title == "Fetch one",
          "a failed GetItem must not change the local event");
}

void TestExchangeWeeklyRecurrenceMapping() {
  const auto repository = MakeRepository("cppwiki-ews-calendar-recurrence-test");
  storage::RepositoryDocumentAccess access(repository);
  calendar::CalendarService calendar_service(access, "default");
  std::string error;
  EwsCalendarStub stub;
  auto item = MakeStubItem("ews-recurring", "Weekly Exchange event", "2026-01-05T09:00:00Z",
                           "2026-01-05T10:00:00Z");
  item.attendee_email.clear();
  item.attendee_name.clear();
  item.recurrence_xml =
      "<t:Recurrence><t:WeeklyRecurrence><t:Interval>2</t:Interval>"
      "<t:DaysOfWeek>Monday Wednesday</t:DaysOfWeek>"
      "<t:FirstDayOfWeek>Sunday</t:FirstDayOfWeek></t:WeeklyRecurrence>"
      "<t:EndDateRecurrence><t:StartDate>2026-01-05</t:StartDate>"
      "<t:EndDate>2026-02-02</t:EndDate></t:EndDateRecurrence></t:Recurrence>"
      "<t:DeletedOccurrences><t:Occurrence>"
      "<t:ItemId Id=\"ews-recurring\" ChangeKey=\"ck\"/>"
      "<t:OriginalStart>2026-01-12T09:00:00Z</t:OriginalStart>"
      "<t:Start>2026-01-12T09:00:00Z</t:Start><t:End>2026-01-12T10:00:00Z</t:End>"
      "</t:Occurrence></t:DeletedOccurrences>";
  stub.AddItem(std::move(item));
  stub.SetChanges({{.sync_state = "state-1", .created = {"ews-recurring"}}});
  const auto data_dir =
      std::filesystem::temp_directory_path() / "cppwiki-ews-calendar-recurrence-data";
  std::filesystem::remove_all(data_dir);
  std::filesystem::create_directories(data_dir);
  mail::EwsConfig ews;
  ews.url = stub.Url();
  ews.username = "user";
  ews.password = "password";
  ews.auth = "basic";
  ews.allowed_hosts = {"127.0.0.1"};
  mail::EwsCalendarSyncConfig config;
  config.ews = ews;
  config.workspace_id = "default";
  config.state_path = data_dir / "ews_calendar_state.json";
  const auto result = RunSync(config, access, &error);
  Require(result && result->imported == 1, "the recurring Exchange event should import: " + error);
  const auto events = calendar_service.LoadEvents(&error);
  Require(events.size() == 1, "one recurring event should exist");
  const auto& recurrence = events[0].document.recurrence;
  Require(recurrence.frequency == document::CalendarRecurrenceFrequency::kWeekly &&
              recurrence.interval == 2 && recurrence.weekdays.size() == 2 &&
              recurrence.weekdays[0] == 1 && recurrence.weekdays[1] == 3 &&
              recurrence.until == "2026-02-02" && recurrence.exclusions.size() == 1 &&
              recurrence.exclusions[0] == "2026-01-12T12:00:00",
          std::string("the Exchange weekly recurrence should map to the local recurrence model "
                      "(frequency=") +
              std::string(document::ToString(recurrence.frequency)) +
              ", interval=" + std::to_string(recurrence.interval) +
              ", weekday_count=" + std::to_string(recurrence.weekdays.size()) +
              ", until=" + recurrence.until + ", start=" + events[0].document.start + ")");
}

}  // namespace

int main(int argc, char** argv) {
  QCoreApplication application(argc, argv);
  TestCalendarSyncCreateUpdateDelete();
  TestLocalEditConflictAndLocalDeletionRespected();
  TestFailedFetchDoesNotAdvanceSyncState();
  TestExchangeWeeklyRecurrenceMapping();
  std::cout << "EWS calendar sync tests passed\n";
  return EXIT_SUCCESS;
}
