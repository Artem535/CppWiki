#ifndef CPPWIKI_SRC_CALENDAR_CALENDAR_SERVICE_H_
#define CPPWIKI_SRC_CALENDAR_CALENDAR_SERVICE_H_

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "document/calendar_entities_schema.h"
#include "plugins/api/services.h"

namespace cppwiki::calendar {

struct CalendarEventEntry {
  std::string id;
  std::int64_t content_version = 0;
  document::CalendarEventDocument document;
};

struct ClientProfileEntry {
  std::string id;
  std::int64_t content_version = 0;
  document::ClientProfileDocument document;
};

struct ColleagueProfileEntry {
  std::string id;
  std::int64_t content_version = 0;
  document::ColleagueProfileDocument document;
};

struct ColleagueGroupEntry {
  std::string id;
  std::int64_t content_version = 0;
  document::ColleagueGroupDocument document;
};

enum class EventEditScope { kThisOccurrence, kThisAndFuture, kWholeSeries };

// Calendar domain service over the platform IDocumentAccess facade. It never touches the
// repository directly; the calendar plugin holds the scoped access, this class only uses it.
class CalendarService final {
 public:
  CalendarService(plugins::IDocumentAccess& documents, std::string workspace_id);

  [[nodiscard]] auto WorkspaceId() const -> const std::string&;

  [[nodiscard]] auto LoadEvents(std::string* error = nullptr) const
      -> std::vector<CalendarEventEntry>;
  [[nodiscard]] auto LoadClients(std::string* error = nullptr) const
      -> std::vector<ClientProfileEntry>;
  [[nodiscard]] auto LoadColleagues(std::string* error = nullptr) const
      -> std::vector<ColleagueProfileEntry>;
  [[nodiscard]] auto LoadGroups(std::string* error = nullptr) const
      -> std::vector<ColleagueGroupEntry>;

  [[nodiscard]] auto CreateEvent(const document::CalendarEventDocument& event,
                                 std::string* error = nullptr) -> std::optional<std::string>;
  auto UpdateEvent(std::string_view id, const document::CalendarEventDocument& event,
                   EventEditScope scope, std::string_view occurrence_start,
                   std::string* error = nullptr) -> bool;
  auto DeleteEvent(std::string_view id, EventEditScope scope, std::string_view occurrence_start,
                   std::string* error = nullptr) -> bool;

  [[nodiscard]] auto CreateClient(const document::ClientProfileDocument& client,
                                  std::string* error = nullptr) -> std::optional<std::string>;
  auto UpdateClient(std::string_view id, const document::ClientProfileDocument& client,
                    std::string* error = nullptr) -> bool;
  auto DeleteClient(std::string_view id, std::string* error = nullptr) -> bool;

  [[nodiscard]] auto CreateColleague(const document::ColleagueProfileDocument& colleague,
                                     std::string* error = nullptr) -> std::optional<std::string>;
  auto UpdateColleague(std::string_view id, const document::ColleagueProfileDocument& colleague,
                       std::string* error = nullptr) -> bool;
  auto DeleteColleague(std::string_view id, std::string* error = nullptr) -> bool;

  [[nodiscard]] auto CreateGroup(const document::ColleagueGroupDocument& group,
                                 std::string* error = nullptr) -> std::optional<std::string>;
  auto UpdateGroup(std::string_view id, const document::ColleagueGroupDocument& group,
                   std::string* error = nullptr) -> bool;
  auto DeleteGroup(std::string_view id, std::string* error = nullptr) -> bool;

 private:
  plugins::IDocumentAccess& documents_;
  std::string workspace_id_;
};

}  // namespace cppwiki::calendar

#endif  // CPPWIKI_SRC_CALENDAR_CALENDAR_SERVICE_H_
