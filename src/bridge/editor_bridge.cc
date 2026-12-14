#include "editor_bridge.h"

#include <spdlog/spdlog.h>

#include <QBuffer>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIODevice>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QMetaObject>
#include <QMimeData>
#include <QMimeDatabase>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcessEnvironment>
#include <QSaveFile>
#include <QUrl>
#include <QVariant>
#include <QWidget>
#include <algorithm>
#include <cstdint>
#include <map>
#include <memory>
#include <queue>
#include <set>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "auth/ai_api_key_store.h"
#include "core/ai_endpoint.h"
#include "core/constants.h"
#include "core/qt_string.h"
#include "core/uuid.h"
#include "document/document.h"
#include "document/document_validator.h"
#include "knowledge/knowledge_record.h"
#include "storage/local_document_repository.h"

namespace cppwiki::bridge {

namespace {

auto SuccessResponse(const QVariant& result) -> QVariantMap {
  return QVariantMap{
      {QStringLiteral("apiVersion"), constants::kBridgeApiVersion},
      {QStringLiteral("ok"), true},
      {QStringLiteral("result"), result},
  };
}

auto ErrorResponse(const QString& code, const QString& message) -> QVariantMap {
  return QVariantMap{
      {QStringLiteral("apiVersion"), constants::kBridgeApiVersion},
      {QStringLiteral("ok"), false},
      {QStringLiteral("error"),
       QVariantMap{
           {QStringLiteral("code"), code},
           {QStringLiteral("message"), message},
       }},
  };
}

auto BridgeInfo(bool ai_features_enabled, bool ai_autocomplete_enabled,
                bool ai_inline_suggestions_enabled) -> QVariantMap {
  return QVariantMap{
      {QStringLiteral("apiVersion"), constants::kBridgeApiVersion},
      {QStringLiteral("namespace"), ToQString(constants::kDocumentsBridgeNamespace)},
      {QStringLiteral("aiFeaturesEnabled"), ai_features_enabled},
      {QStringLiteral("aiAutocompleteEnabled"), ai_autocomplete_enabled},
      {QStringLiteral("aiInlineSuggestionsEnabled"), ai_inline_suggestions_enabled},
      {QStringLiteral("methods"),
       QVariantList{
           ToQString(constants::kBridgeMethodGetBridgeInfo),
           ToQString(constants::kBridgeMethodGetInitialDocument),
           ToQString(constants::kBridgeMethodListDocuments),
           ToQString(constants::kBridgeMethodCreateDocument),
           ToQString(constants::kBridgeMethodCreateChildDocument),
           ToQString(constants::kBridgeMethodRenameDocument),
           ToQString(constants::kBridgeMethodLoadDocument),
           ToQString(constants::kBridgeMethodOpenDocument),
           ToQString(constants::kBridgeMethodUpdateSnapshot),
           ToQString(constants::kBridgeMethodExportTextToFile),
           ToQString(constants::kBridgeMethodImportTextFromFile),
           ToQString(constants::kBridgeMethodBeginAttachmentUpload),
           ToQString(constants::kBridgeMethodAppendAttachmentChunk),
           ToQString(constants::kBridgeMethodCompleteAttachmentUpload),
           ToQString(constants::kBridgeMethodCancelAttachmentUpload),
           ToQString(constants::kBridgeMethodSaveAttachmentToFile),
           ToQString(constants::kBridgeMethodPasteClipboardAttachment),
           QStringLiteral("listPropertyDefinitions"),
           QStringLiteral("savePropertyDefinition"),
           QStringLiteral("retirePropertyDefinition"),
           QStringLiteral("listPagePropertyValues"),
           QStringLiteral("savePagePropertyValue"),
           QStringLiteral("deletePagePropertyValue"),
       }},
  };
}

constexpr qsizetype kAttachmentUploadChunkSize = 256 * 1024;

auto InlineText(QString text) -> QJsonArray {
  QJsonObject content;
  content.insert(QStringLiteral("type"), QStringLiteral("text"));
  content.insert(QStringLiteral("text"), std::move(text));
  content.insert(QStringLiteral("styles"), QJsonObject{});
  return QJsonArray{content};
}

auto MakeBlock(const QString& id, const QString& type, const QJsonArray& content,
               QJsonObject props = {}) -> QJsonObject {
  QJsonObject block;
  block.insert(QStringLiteral("id"), id);
  block.insert(QStringLiteral("type"), type);
  if (!props.isEmpty()) {
    block.insert(QStringLiteral("props"), props);
  }
  block.insert(QStringLiteral("content"), content);
  block.insert(QStringLiteral("children"), QJsonArray{});
  return block;
}

auto WelcomeBlocks() -> QJsonArray {
  QJsonObject heading_props;
  heading_props.insert(QStringLiteral("level"), 1);

  return QJsonArray{
      MakeBlock(QString::fromStdString(GenerateUuidString()), QStringLiteral("heading"),
                InlineText(ToQString(constants::kDefaultPageTitle)), heading_props),
      MakeBlock(QString::fromStdString(GenerateUuidString()), QStringLiteral("paragraph"),
                InlineText(ToQString(constants::kDefaultPageBodyText))),
  };
}

auto MakeDocumentSnapshotJson(const std::string& id, const std::string& title,
                              const QJsonArray& blocks) -> QByteArray {
  QJsonObject document;
  document.insert(QStringLiteral("id"), QString::fromStdString(id));
  document.insert(QStringLiteral("schema_version"), static_cast<int>(document::SchemaVersion::kV1));
  document.insert(QStringLiteral("title"), QString::fromStdString(title));
  document.insert(QStringLiteral("blocks"), blocks);
  return QJsonDocument(document).toJson(QJsonDocument::Compact);
}

auto BlocksFromRawSnapshotJson(const std::string& raw_snapshot_json)
    -> std::variant<QVariantList, QString> {
  QJsonParseError error;
  const auto json = QJsonDocument::fromJson(QByteArray::fromStdString(raw_snapshot_json), &error);
  if (error.error != QJsonParseError::NoError) {
    return QStringLiteral("Stored document snapshot is not valid JSON: %1")
        .arg(error.errorString());
  }
  if (json.isArray()) {
    return json.array().toVariantList();
  }
  if (json.isObject()) {
    const auto blocks = json.object().value(QStringLiteral("blocks"));
    if (blocks.isArray()) {
      return blocks.toArray().toVariantList();
    }
  }

  return QStringLiteral("Stored document snapshot does not contain a block array.");
}

auto ExtractBlocks(const QByteArray& snapshot_bytes) -> std::variant<QJsonArray, QString> {
  QJsonParseError error;
  const auto json = QJsonDocument::fromJson(snapshot_bytes, &error);
  if (error.error != QJsonParseError::NoError) {
    return QStringLiteral("Snapshot payload is not valid JSON: %1").arg(error.errorString());
  }
  if (json.isArray()) {
    return json.array();
  }
  if (json.isObject()) {
    const auto blocks = json.object().value(QStringLiteral("blocks"));
    if (blocks.isArray()) {
      return blocks.toArray();
    }
  }
  return QStringLiteral("Snapshot payload does not contain a block array.");
}

auto OptionalStringToVariant(const std::optional<std::string>& value) -> QVariant {
  if (!value) {
    return QVariant{};
  }
  return QString::fromStdString(*value);
}

auto NormalizeWorkspaceId(QString workspace_id) -> QString {
  const auto trimmed = workspace_id.trimmed();
  return trimmed.isEmpty() ? QStringLiteral("default") : trimmed;
}

auto EffectiveWorkspaceId(const std::string& workspace_id) -> std::string {
  return workspace_id.empty() ? std::string("default") : workspace_id;
}

auto ProcessAuthorId() -> std::string {
  const auto environment = QProcessEnvironment::systemEnvironment();
  const auto author = environment.value(QStringLiteral("USER"));
  if (!author.isEmpty()) {
    return author.toStdString();
  }

  const auto username = environment.value(QStringLiteral("USERNAME"));
  if (!username.isEmpty()) {
    return username.toStdString();
  }

  return "unknown";
}

auto EffectiveAuthorId(const QString& author_id) -> std::string {
  const auto trimmed = author_id.trimmed();
  if (!trimmed.isEmpty()) {
    return trimmed.toStdString();
  }
  return ProcessAuthorId();
}

auto MetadataToVariant(const document::PageMetadata& metadata) -> QVariantMap {
  return QVariantMap{
      {QStringLiteral("id"), QString::fromStdString(metadata.id)},
      {QStringLiteral("kind"), QString::fromStdString(document::ToDocumentKindKey(metadata.kind))},
      {QStringLiteral("title"), QString::fromStdString(metadata.title)},
      {QStringLiteral("parentId"), OptionalStringToVariant(metadata.parent_id)},
      {QStringLiteral("sortOrder"), metadata.sort_order},
      {QStringLiteral("workspaceId"),
       QString::fromStdString(EffectiveWorkspaceId(metadata.workspace_id))},
      {QStringLiteral("createdBy"), QString::fromStdString(metadata.created_by)},
      {QStringLiteral("updatedBy"), QString::fromStdString(metadata.updated_by)},
      {QStringLiteral("contentVersion"), static_cast<qlonglong>(metadata.content_version)},
      {QStringLiteral("createdAt"), QString::fromStdString(metadata.created_at)},
      {QStringLiteral("updatedAt"), QString::fromStdString(metadata.updated_at)},
      {QStringLiteral("trashedAt"), OptionalStringToVariant(metadata.trashed_at)},
  };
}

auto CurrentUtcTimestamp() -> std::string;

auto PropertyValueKindFromKey(const QString& key) -> knowledge::PropertyValueKind {
  if (key == QStringLiteral("number"))
    return knowledge::PropertyValueKind::kNumber;
  if (key == QStringLiteral("date"))
    return knowledge::PropertyValueKind::kDate;
  if (key == QStringLiteral("checkbox"))
    return knowledge::PropertyValueKind::kCheckbox;
  if (key == QStringLiteral("select"))
    return knowledge::PropertyValueKind::kSelect;
  if (key == QStringLiteral("multiSelect"))
    return knowledge::PropertyValueKind::kMultiSelect;
  if (key == QStringLiteral("tags"))
    return knowledge::PropertyValueKind::kTags;
  if (key == QStringLiteral("relation"))
    return knowledge::PropertyValueKind::kRelation;
  return knowledge::PropertyValueKind::kText;
}

auto PropertyValueKindToKey(knowledge::PropertyValueKind kind) -> QString {
  switch (kind) {
    case knowledge::PropertyValueKind::kNumber:
      return QStringLiteral("number");
    case knowledge::PropertyValueKind::kDate:
      return QStringLiteral("date");
    case knowledge::PropertyValueKind::kCheckbox:
      return QStringLiteral("checkbox");
    case knowledge::PropertyValueKind::kSelect:
      return QStringLiteral("select");
    case knowledge::PropertyValueKind::kMultiSelect:
      return QStringLiteral("multiSelect");
    case knowledge::PropertyValueKind::kTags:
      return QStringLiteral("tags");
    case knowledge::PropertyValueKind::kRelation:
      return QStringLiteral("relation");
    case knowledge::PropertyValueKind::kText:
      return QStringLiteral("text");
  }
  return QStringLiteral("text");
}

auto AuditToVariant(const knowledge::AuditMetadata& audit) -> QVariantMap {
  return {{QStringLiteral("createdAt"), QString::fromStdString(audit.created_at)},
          {QStringLiteral("updatedAt"), QString::fromStdString(audit.updated_at)},
          {QStringLiteral("createdBy"), QString::fromStdString(audit.created_by)},
          {QStringLiteral("updatedBy"), QString::fromStdString(audit.updated_by)}};
}

auto PropertyDefinitionToVariant(const knowledge::PropertyDefinition& definition) -> QVariantMap {
  QStringList options;
  for (const auto& option : definition.options)
    options.append(QString::fromStdString(option));
  return {{QStringLiteral("id"), QString::fromStdString(definition.id)},
          {QStringLiteral("workspaceId"), QString::fromStdString(definition.workspace_id)},
          {QStringLiteral("name"), QString::fromStdString(definition.name)},
          {QStringLiteral("groupName"),
           definition.group_name ? QString::fromStdString(*definition.group_name) : QVariant{}},
          {QStringLiteral("valueKind"), PropertyValueKindToKey(definition.value_kind)},
          {QStringLiteral("options"), options},
          {QStringLiteral("state"), definition.state == knowledge::RecordState::kRetired
                                        ? QStringLiteral("retired")
                                        : QStringLiteral("active")},
          {QStringLiteral("audit"), AuditToVariant(definition.audit)}};
}

auto PagePropertyValueToVariant(const knowledge::PagePropertyValue& value) -> QVariantMap {
  QStringList values;
  for (const auto& item : value.values)
    values.append(QString::fromStdString(item));
  return {{QStringLiteral("id"), QString::fromStdString(value.id)},
          {QStringLiteral("workspaceId"), QString::fromStdString(value.workspace_id)},
          {QStringLiteral("pageId"), QString::fromStdString(value.page_id)},
          {QStringLiteral("propertyDefinitionId"),
           QString::fromStdString(value.property_definition_id)},
          {QStringLiteral("values"), values},
          {QStringLiteral("audit"), AuditToVariant(value.audit)}};
}

auto AuditFromVariant(const QVariantMap& map) -> knowledge::AuditMetadata {
  return {.created_at = map.value(QStringLiteral("createdAt")).toString().toStdString(),
          .updated_at = map.value(QStringLiteral("updatedAt")).toString().toStdString(),
          .created_by = map.value(QStringLiteral("createdBy")).toString().toStdString(),
          .updated_by = map.value(QStringLiteral("updatedBy")).toString().toStdString()};
}

auto PropertyDefinitionFromVariant(const QVariantMap& map, const QString& workspace_id,
                                   const QString& author_id) -> knowledge::PropertyDefinition {
  const auto now = CurrentUtcTimestamp();
  const auto audit_map = map.value(QStringLiteral("audit")).toMap();
  auto audit = audit_map.isEmpty()
                   ? knowledge::AuditMetadata{now, now, EffectiveAuthorId(author_id),
                                              EffectiveAuthorId(author_id)}
                   : AuditFromVariant(audit_map);
  const auto options = map.value(QStringLiteral("options")).toStringList();
  return {.id = map.value(QStringLiteral("id")).toString().toStdString(),
          .workspace_id = workspace_id.toStdString(),
          .name = map.value(QStringLiteral("name")).toString().trimmed().toStdString(),
          .group_name =
              map.value(QStringLiteral("groupName")).toString().trimmed().isEmpty()
                  ? std::nullopt
                  : std::make_optional(
                        map.value(QStringLiteral("groupName")).toString().trimmed().toStdString()),
          .value_kind = PropertyValueKindFromKey(map.value(QStringLiteral("valueKind")).toString()),
          .options =
              [&options] {
                std::vector<std::string> result;
                for (const auto& option : options)
                  result.push_back(option.toStdString());
                return result;
              }(),
          .state = map.value(QStringLiteral("state")).toString() == QStringLiteral("retired")
                       ? knowledge::RecordState::kRetired
                       : knowledge::RecordState::kActive,
          .audit = std::move(audit)};
}

// Issue #165: which side of the trash a listing call wants. The normal document tree
// (kExcludeTrashed) must never show a trashed page; the trash view (kOnlyTrashed) must show
// nothing else.
enum class TrashFilter { kExcludeTrashed, kOnlyTrashed };

auto DocumentSummariesToVariant(const std::vector<storage::DocumentSummary>& documents,
                                const QString& current_workspace_id,
                                TrashFilter trash_filter = TrashFilter::kExcludeTrashed)
    -> QVariantList {
  QVariantList result;
  for (const auto& document : documents) {
    const auto workspace_id = QString::fromStdString(EffectiveWorkspaceId(document.workspace_id));
    if (workspace_id != current_workspace_id) {
      continue;
    }
    const bool is_trashed = document.trashed_at.has_value();
    if ((trash_filter == TrashFilter::kExcludeTrashed && is_trashed) ||
        (trash_filter == TrashFilter::kOnlyTrashed && !is_trashed)) {
      continue;
    }

    result.append(QVariantMap{
        {QStringLiteral("id"), QString::fromStdString(document.id)},
        {QStringLiteral("kind"),
         QString::fromStdString(document::ToDocumentKindKey(document.kind))},
        {QStringLiteral("title"), QString::fromStdString(document.title)},
        {QStringLiteral("parentId"), OptionalStringToVariant(document.parent_id)},
        {QStringLiteral("sortOrder"), document.sort_order},
        {QStringLiteral("workspaceId"), workspace_id},
        {QStringLiteral("createdBy"), QString::fromStdString(document.created_by)},
        {QStringLiteral("updatedBy"), QString::fromStdString(document.updated_by)},
        {QStringLiteral("contentVersion"), static_cast<qlonglong>(document.content_version)},
        {QStringLiteral("createdAt"), QString::fromStdString(document.created_at)},
        {QStringLiteral("updatedAt"), QString::fromStdString(document.updated_at)},
        {QStringLiteral("trashedAt"), OptionalStringToVariant(document.trashed_at)},
    });
  }
  return result;
}

auto CurrentUtcTimestamp() -> std::string {
  return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
}

void ApplyDocumentMutationAudit(document::PageMetadata& metadata, const QString& author_id) {
  metadata.updated_at = CurrentUtcTimestamp();
  metadata.updated_by = EffectiveAuthorId(author_id);
  if (metadata.content_version < 1) {
    metadata.content_version = 1;
  } else {
    ++metadata.content_version;
  }
}

// Issue #166: count-based cap (simplest retention rule, per the issue's own scope note) so a
// long-lived, frequently-edited document's revision history doesn't grow local storage
// unboundedly. Deletes the oldest revisions beyond the cap; ListDocumentRevisions() already
// returns newest-first, so the tail past kMaxRevisionsPerDocument is exactly what to prune.
constexpr std::size_t kMaxRevisionsPerDocument = 20;

void PruneOldDocumentRevisions(storage::LocalDocumentRepository& repository,
                               const std::string& document_id) {
  auto listed = repository.ListDocumentRevisions(document_id);
  if (listed.error || listed.revisions.size() <= kMaxRevisionsPerDocument) {
    return;
  }
  for (std::size_t i = kMaxRevisionsPerDocument; i < listed.revisions.size(); ++i) {
    repository.DeleteDocumentRevision(listed.revisions[i].id);
  }
}

// Issue #166: snapshots `document`'s current (about-to-be-overwritten) content as a new
// revision. Failures are logged but not surfaced as a save error -- losing revision history is
// far less bad than losing the edit the user just made, and updateSnapshot()/
// restoreDocumentRevision() have both already committed the new content by the time this runs.
void RecordDocumentRevision(storage::LocalDocumentRepository& repository,
                            const storage::DocumentRecord& document) {
  auto save_result = repository.SaveDocumentRevision(storage::DocumentRevisionRecord{
      .id = GenerateUuidString(),
      .document_id = document.metadata.id,
      .workspace_id = document.metadata.workspace_id,
      .raw_snapshot_json = document.raw_snapshot_json,
      .title = document.metadata.title,
      .saved_at = CurrentUtcTimestamp(),
  });
  if (save_result.error) {
    spdlog::warn("Failed to record document revision for {}: {}", document.metadata.id,
                 save_result.error->message);
    return;
  }
  PruneOldDocumentRevisions(repository, document.metadata.id);
}

auto MakeWelcomeRecord(const QString& workspace_id, const QString& author_id)
    -> storage::DocumentRecord {
  const auto id = GenerateUuidString();
  const auto title = std::string(constants::kDefaultPageTitle);
  const auto now = CurrentUtcTimestamp();
  const auto blocks = WelcomeBlocks();
  const auto raw_snapshot_json = MakeDocumentSnapshotJson(id, title, blocks);

  return storage::DocumentRecord{
      .metadata =
          document::PageMetadata{
              .id = id,
              .schema_version = document::SchemaVersion::kV1,
              .title = title,
              .workspace_id = workspace_id.toStdString(),
              .parent_id = std::nullopt,
              .sort_order = 0,
              .created_at = now,
              .updated_at = now,
              .created_by = EffectiveAuthorId(author_id),
              .updated_by = EffectiveAuthorId(author_id),
              .content_version = 1,
          },
      .snapshot =
          document::BlockNoteDocumentSnapshot{
              .id = id,
              .schema_version = static_cast<std::int32_t>(document::SchemaVersion::kV1),
              .title = title,
              .blocks = std::vector<document::BlockNoteBlockSnapshot>{},
          },
      .raw_snapshot_json = std::string(raw_snapshot_json.constData(),
                                       static_cast<std::size_t>(raw_snapshot_json.size())),
  };
}

// Minimal, valid nbformat v4 document with no cells — the seed content for a newly created
// kJupyterNotebook document. Deliberately not a full nbformat schema (validation of that shape
// is out of scope per #52); just enough for NotebookView.tsx to render an empty notebook.
auto MakeEmptyNotebookSnapshotJson() -> QByteArray {
  QJsonObject notebook;
  notebook.insert(QStringLiteral("cells"), QJsonArray{});
  notebook.insert(QStringLiteral("metadata"), QJsonObject{});
  notebook.insert(QStringLiteral("nbformat"), 4);
  notebook.insert(QStringLiteral("nbformat_minor"), 5);
  return QJsonDocument(notebook).toJson(QJsonDocument::Compact);
}

// Minimal, valid Excalidraw scene with no elements — the seed content for a newly created
// kExcalidrawCanvas document. Shape must match ExcalidrawSceneJson (frontend/editor/src/canvas/
// excalidrawScene.ts): {type: "excalidraw", version: 2, elements: [], appState: {...}, files: {}}.
auto MakeEmptyExcalidrawSceneSnapshotJson() -> QByteArray {
  QJsonObject scene;
  scene.insert(QStringLiteral("type"), QStringLiteral("excalidraw"));
  scene.insert(QStringLiteral("version"), 2);
  scene.insert(QStringLiteral("elements"), QJsonArray{});
  scene.insert(QStringLiteral("appState"), QJsonObject{});
  scene.insert(QStringLiteral("files"), QJsonObject{});
  return QJsonDocument(scene).toJson(QJsonDocument::Compact);
}

// Minimal, valid OpenAPI 3.0 document with no paths — the seed content for a newly created
// kOpenApiSpec document (issue #107). JSON only for v1 (no YAML support); the shape just needs
// to be well-formed JSON with the fields swagger-ui-react (frontend/editor/src/openapi/
// OpenApiSpecView.tsx) expects to render an empty spec.
auto MakeEmptyOpenApiSpecSnapshotJson() -> QByteArray {
  QJsonObject info;
  info.insert(QStringLiteral("title"), QStringLiteral("New API"));
  info.insert(QStringLiteral("version"), QStringLiteral("1.0.0"));

  QJsonObject spec;
  spec.insert(QStringLiteral("openapi"), QStringLiteral("3.0.0"));
  spec.insert(QStringLiteral("info"), info);
  spec.insert(QStringLiteral("paths"), QJsonObject{});
  return QJsonDocument(spec).toJson(QJsonDocument::Compact);
}

// Minimal seed content for a newly created kProjectBoard document: an empty task list plus a
// default set of Kanban columns, matching the shared task/column schema frontend/editor/src/
// project/ProjectBoardView.tsx's Gantt/Kanban/DataGrid views all read from.
auto MakeEmptyProjectBoardSnapshotJson() -> QByteArray {
  QJsonObject board;
  board.insert(QStringLiteral("tasks"), QJsonArray{});
  QJsonArray columns;
  for (const auto& [id, label] :
       {std::pair{"todo", "To do"}, std::pair{"inProgress", "In progress"},
        std::pair{"done", "Done"}}) {
    QJsonObject column;
    column.insert(QStringLiteral("id"), QString::fromLatin1(id));
    column.insert(QStringLiteral("label"), QString::fromLatin1(label));
    columns.append(column);
  }
  board.insert(QStringLiteral("columns"), columns);
  return QJsonDocument(board).toJson(QJsonDocument::Compact);
}

auto MakeNewDocumentRecord(std::optional<std::string> parent_id = std::nullopt,
                           std::int32_t sort_order = 0,
                           QString workspace_id = QStringLiteral("default"), QString author_id = {},
                           document::DocumentKind kind = document::DocumentKind::kWikiPage)
    -> storage::DocumentRecord {
  const auto id = GenerateUuidString();
  const auto title = std::string(constants::kNewDocumentTitle);
  const auto now = CurrentUtcTimestamp();

  const auto raw_snapshot_json = [&]() -> QByteArray {
    switch (kind) {
      case document::DocumentKind::kJupyterNotebook:
        return MakeEmptyNotebookSnapshotJson();
      case document::DocumentKind::kExcalidrawCanvas:
        return MakeEmptyExcalidrawSceneSnapshotJson();
      case document::DocumentKind::kOpenApiSpec:
        return MakeEmptyOpenApiSpecSnapshotJson();
      case document::DocumentKind::kProjectBoard:
        return MakeEmptyProjectBoardSnapshotJson();
      case document::DocumentKind::kWikiPage:
        return MakeDocumentSnapshotJson(id, title, QJsonArray{});
    }
    return MakeDocumentSnapshotJson(id, title, QJsonArray{});
  }();

  return storage::DocumentRecord{
      .metadata =
          document::PageMetadata{
              .id = id,
              .schema_version = document::SchemaVersion::kV1,
              .kind = kind,
              .title = title,
              .workspace_id = workspace_id.toStdString(),
              .parent_id = std::move(parent_id),
              .sort_order = sort_order,
              .created_at = now,
              .updated_at = now,
              .created_by = EffectiveAuthorId(author_id),
              .updated_by = EffectiveAuthorId(author_id),
              .content_version = 1,
          },
      .snapshot =
          document::BlockNoteDocumentSnapshot{
              .id = id,
              .schema_version = static_cast<std::int32_t>(document::SchemaVersion::kV1),
              .title = title,
              .blocks = std::vector<document::BlockNoteBlockSnapshot>{},
          },
      .raw_snapshot_json = std::string(raw_snapshot_json.constData(),
                                       static_cast<std::size_t>(raw_snapshot_json.size())),
  };
}

// Issue #219: base set of properties a new page of a given kind should start with, so a fresh
// page doesn't open with an empty properties strip. A definition is reused across pages -- of
// the same or a different kind -- only when an existing one matches on name, value kind AND
// options; "Status" therefore stays a single shared definition when two kinds happen to use the
// exact same option set, but gets its own definition when a kind's vocabulary differs (e.g. a
// wiki page's Draft/Published vs. a project board's Not started/In progress/Done), instead of
// silently reusing -- and corrupting -- whichever options happened to be saved first.
struct DefaultPropertySpec {
  std::string name;
  knowledge::PropertyValueKind value_kind{knowledge::PropertyValueKind::kText};
  std::vector<std::string> options;
  // The value seeded into the new page's PagePropertyValue. Left empty when the value should be
  // derived from the document being created instead (see defaults_to_creator).
  std::vector<std::string> default_values;
  bool defaults_to_creator = false;
};

auto OwnerDefaultPropertySpec() -> DefaultPropertySpec {
  return DefaultPropertySpec{
      .name = "Owner",
      .value_kind = knowledge::PropertyValueKind::kText,
      .defaults_to_creator = true,
  };
}

auto DefaultPropertySpecsForKind(document::DocumentKind kind) -> std::vector<DefaultPropertySpec> {
  switch (kind) {
    case document::DocumentKind::kProjectBoard:
      return {
          DefaultPropertySpec{
              .name = "Status",
              .value_kind = knowledge::PropertyValueKind::kSelect,
              .options = {"Not started", "In progress", "Done"},
              .default_values = {"Not started"},
          },
          OwnerDefaultPropertySpec(),
      };
    case document::DocumentKind::kWikiPage:
      return {
          DefaultPropertySpec{
              .name = "Status",
              .value_kind = knowledge::PropertyValueKind::kSelect,
              .options = {"Draft", "Published"},
              .default_values = {"Draft"},
          },
          OwnerDefaultPropertySpec(),
      };
    case document::DocumentKind::kJupyterNotebook:
      return {
          DefaultPropertySpec{
              .name = "Status",
              .value_kind = knowledge::PropertyValueKind::kSelect,
              .options = {"Draft", "Reviewed"},
              .default_values = {"Draft"},
          },
          OwnerDefaultPropertySpec(),
      };
    case document::DocumentKind::kExcalidrawCanvas:
      return {
          DefaultPropertySpec{
              .name = "Status",
              .value_kind = knowledge::PropertyValueKind::kSelect,
              .options = {"Draft", "Final"},
              .default_values = {"Draft"},
          },
          OwnerDefaultPropertySpec(),
      };
    case document::DocumentKind::kOpenApiSpec:
      return {
          DefaultPropertySpec{
              .name = "Status",
              .value_kind = knowledge::PropertyValueKind::kSelect,
              .options = {"Draft", "Stable", "Deprecated"},
              .default_values = {"Draft"},
          },
          OwnerDefaultPropertySpec(),
      };
  }
  return {};
}

// Best-effort: a page is fully created once SaveDocument() above succeeds, so a seeding failure
// (e.g. a knowledge-record validation error) is logged and skipped rather than surfaced as a
// document-creation error.
void SeedDefaultPropertiesForNewDocument(
    const std::shared_ptr<storage::LocalDocumentRepository>& repository,
    const document::PageMetadata& metadata, const std::string& owner_display_name) {
  const auto specs = DefaultPropertySpecsForKind(metadata.kind);
  if (specs.empty() || !repository) {
    return;
  }

  // Prefer a human-readable name (username/email) for the seeded Owner value; created_by is the
  // OIDC subject claim, which is stable but not meant to be shown to people (see
  // gui::page_helpers::AuthorDisplayNameFromBootstrap).
  const auto& owner_value =
      owner_display_name.empty() ? metadata.created_by : owner_display_name;

  const auto existing = repository->ListPropertyDefinitions(metadata.workspace_id);
  const auto now = CurrentUtcTimestamp();

  for (const auto& spec : specs) {
    const auto found = std::find_if(
        existing.definitions.begin(), existing.definitions.end(), [&](const auto& definition) {
          return definition.state == knowledge::RecordState::kActive &&
                definition.name == spec.name && definition.value_kind == spec.value_kind &&
                definition.options == spec.options;
        });

    knowledge::PropertyDefinition definition;
    if (found != existing.definitions.end()) {
      definition = *found;
    } else {
      definition = knowledge::PropertyDefinition{
          .id = GenerateUuidString(),
          .workspace_id = metadata.workspace_id,
          .name = spec.name,
          .value_kind = spec.value_kind,
          .options = spec.options,
          .audit = knowledge::AuditMetadata{.created_at = now, .updated_at = now,
                                            .created_by = metadata.created_by,
                                            .updated_by = metadata.created_by},
      };
      if (repository->SavePropertyDefinition(definition).error) {
        spdlog::warn("Skipping default property '{}': failed to save its definition.", spec.name);
        continue;
      }
    }

    const auto values =
        spec.defaults_to_creator ? std::vector<std::string>{owner_value} : spec.default_values;
    if (values.empty()) {
      continue;
    }

    const auto save_result = repository->SavePagePropertyValue(knowledge::PagePropertyValue{
        .id = GenerateUuidString(),
        .workspace_id = metadata.workspace_id,
        .page_id = metadata.id,
        .property_definition_id = definition.id,
        .values = values,
        .audit = knowledge::AuditMetadata{.created_at = now, .updated_at = now,
                                          .created_by = metadata.created_by,
                                          .updated_by = metadata.created_by},
    });
    if (save_result.error) {
      spdlog::warn("Skipping default property '{}': failed to save its page value.", spec.name);
    }
  }
}

auto NextChildSortOrder(std::shared_ptr<storage::LocalDocumentRepository> repository,
                        std::string_view parent_id) -> std::int32_t {
  if (!repository) {
    return 0;
  }
  const auto list_result = repository->ListDocuments();
  std::int32_t max_order = 0;
  bool found_any = false;
  for (const auto& document : list_result.documents) {
    if (document.parent_id && *document.parent_id == parent_id) {
      if (!found_any || document.sort_order > max_order) {
        max_order = document.sort_order;
      }
      found_any = true;
    }
  }
  return found_any ? max_order + 1 : 0;
}

auto ExtractTitle(const document::Document& document, std::string_view fallback_title)
    -> std::string {
  for (const auto& block : document.blocks) {
    if (block.type == document::BlockType::kHeading && block.heading_props &&
        block.heading_props->level == 1 && !block.text_content.empty()) {
      return block.text_content;
    }
  }
  return std::string(fallback_title);
}

// Issue #166: shared by updateSnapshot() (validates JS-authored content) and
// restoreDocumentRevision() (re-applies a previously-saved, already-once-valid revision) -- both
// need the same validate -> extract title/blocks -> reserialize -> stamp-audit-fields pipeline,
// so it lives here once rather than risking the two paths drifting apart.
struct BuiltDocumentRecord {
  std::optional<storage::DocumentRecord> record;
  std::optional<document::ValidationError> error;
};

auto BuildDocumentRecordFromSnapshot(document::PageMetadata base_metadata,
                                     document::DocumentKind kind, const QByteArray& snapshot_bytes,
                                     const QString& author_id) -> BuiltDocumentRecord {
  const auto validation =
      document::DocumentValidator::ParseAndValidateSnapshot(snapshot_bytes, kind);
  if (validation.error) {
    return BuiltDocumentRecord{.record = std::nullopt, .error = validation.error};
  }

  storage::DocumentRecord record;
  record.metadata = std::move(base_metadata);
  record.metadata.schema_version = document::SchemaVersion::kV1;
  record.metadata.kind = kind;
  if (record.metadata.workspace_id.empty()) {
    record.metadata.workspace_id = "default";
  }
  if (record.metadata.created_by.empty()) {
    record.metadata.created_by = EffectiveAuthorId(author_id);
  }
  if (record.metadata.updated_by.empty()) {
    record.metadata.updated_by = record.metadata.created_by;
  }
  if (record.metadata.content_version < 1) {
    record.metadata.content_version = 1;
  }
  if (record.metadata.created_at.empty()) {
    record.metadata.created_at = CurrentUtcTimestamp();
  }

  const bool is_wiki_page = kind == document::DocumentKind::kWikiPage;
  if (is_wiki_page) {
    auto blocks = ExtractBlocks(snapshot_bytes);
    if (std::holds_alternative<QString>(blocks)) {
      return BuiltDocumentRecord{
          .record = std::nullopt,
          .error =
              document::ValidationError{
                  .code = document::ValidationErrorCode::kInvalidRoot,
                  .message = std::get<QString>(blocks).toStdString(),
              },
      };
    }

    const auto fallback_title = record.metadata.title.empty()
                                    ? std::string_view(constants::kNewDocumentTitle)
                                    : std::string_view(record.metadata.title);
    record.metadata.title = ExtractTitle(*validation.document, fallback_title);
    ApplyDocumentMutationAudit(record.metadata, author_id);
    record.snapshot = *validation.snapshot;
    record.snapshot.id = record.metadata.id;
    record.snapshot.schema_version = static_cast<std::int32_t>(document::SchemaVersion::kV1);
    record.snapshot.title = record.metadata.title;

    const auto raw_snapshot_json = MakeDocumentSnapshotJson(
        record.metadata.id, record.metadata.title, std::get<QJsonArray>(blocks));
    record.raw_snapshot_json = std::string(raw_snapshot_json.constData(),
                                           static_cast<std::size_t>(raw_snapshot_json.size()));
  } else {
    if (record.metadata.title.empty()) {
      record.metadata.title = constants::kNewDocumentTitle;
    }
    ApplyDocumentMutationAudit(record.metadata, author_id);
    record.raw_snapshot_json = validation.raw_snapshot_json;
  }

  return BuiltDocumentRecord{.record = std::move(record), .error = std::nullopt};
}

auto LoadDocumentRecord(std::shared_ptr<storage::LocalDocumentRepository> repository,
                        const QString& page_id, const QString& current_workspace_id)
    -> std::variant<storage::DocumentRecord, QVariantMap> {
  auto result = repository->LoadDocument(page_id.toStdString());
  if (!result.document) {
    return ErrorResponse(
        QStringLiteral("load_failed"),
        QString::fromStdString(result.error ? result.error->message : "Document was not found."));
  }
  if (NormalizeWorkspaceId(QString::fromStdString(
          EffectiveWorkspaceId(result.document->metadata.workspace_id))) != current_workspace_id) {
    return ErrorResponse(QStringLiteral("workspace_mismatch"),
                         QStringLiteral("Document belongs to another workspace."));
  }
  return std::move(*result.document);
}

// Issue #165: shared by TrashDocumentTree/RestoreDocumentTree/PermanentlyDeleteDocumentTree below
// -- each needs the same "root_id plus every descendant" id set (regardless of any document's
// current trashed_at state, since a page's children must move with it whichever direction the
// tree is moving), just applying a different per-id operation over the result.
auto CollectDocumentTreeIds(std::shared_ptr<storage::LocalDocumentRepository> repository,
                            std::string_view root_id)
    -> std::variant<std::vector<std::string>, storage::RepositoryError> {
  auto list_result = repository->ListDocuments();
  if (list_result.error) {
    return std::move(*list_result.error);
  }

  std::multimap<std::string, std::string> children_by_parent;
  for (const auto& document : list_result.documents) {
    if (document.parent_id) {
      children_by_parent.emplace(*document.parent_id, document.id);
    }
  }

  std::queue<std::string> pending;
  std::vector<std::string> tree_ids;
  pending.push(std::string(root_id));
  while (!pending.empty()) {
    auto current = std::move(pending.front());
    pending.pop();
    tree_ids.push_back(current);
    auto [it, end] = children_by_parent.equal_range(current);
    for (; it != end; ++it) {
      pending.push(it->second);
    }
  }
  return tree_ids;
}

auto PermanentlyDeleteDocumentTree(std::shared_ptr<storage::LocalDocumentRepository> repository,
                                   std::string_view root_id)
    -> std::optional<storage::RepositoryError> {
  auto tree_ids_or_error = CollectDocumentTreeIds(repository, root_id);
  if (std::holds_alternative<storage::RepositoryError>(tree_ids_or_error)) {
    return std::get<storage::RepositoryError>(std::move(tree_ids_or_error));
  }
  const auto& tree_ids = std::get<std::vector<std::string>>(tree_ids_or_error);

  for (auto it = tree_ids.rbegin(); it != tree_ids.rend(); ++it) {
    auto delete_result = repository->DeleteDocument(*it);
    if (delete_result.error) {
      return delete_result.error;
    }
  }
  return std::nullopt;
}

// Issue #165: soft-delete. Sets trashed_at on root_id and every descendant via
// LoadDocument+SaveDocument rather than any repository-level trash primitive -- trashed_at is a
// plain PageMetadata field (see ADR notes on DocumentSummary), so no new storage-layer mechanism
// is needed. All-or-nothing isn't enforced here (matching the existing hard-delete tree walk's
// behavior above): a mid-walk error leaves whatever was already trashed, trashed.
auto TrashDocumentTree(std::shared_ptr<storage::LocalDocumentRepository> repository,
                       std::string_view root_id, const std::string& trashed_at)
    -> std::optional<storage::RepositoryError> {
  auto tree_ids_or_error = CollectDocumentTreeIds(repository, root_id);
  if (std::holds_alternative<storage::RepositoryError>(tree_ids_or_error)) {
    return std::get<storage::RepositoryError>(std::move(tree_ids_or_error));
  }
  const auto& tree_ids = std::get<std::vector<std::string>>(tree_ids_or_error);

  for (const auto& id : tree_ids) {
    auto loaded = repository->LoadDocument(id);
    if (!loaded.document) {
      continue;
    }
    loaded.document->metadata.trashed_at = trashed_at;
    auto save_result = repository->SaveDocument(*loaded.document);
    if (save_result.error) {
      return save_result.error;
    }
  }
  return std::nullopt;
}

// Issue #165: restore. Only clears trashed_at on ids that currently have it set, so restoring a
// page whose child was independently trashed at a different time doesn't resurrect that child.
auto RestoreDocumentTree(std::shared_ptr<storage::LocalDocumentRepository> repository,
                         std::string_view root_id) -> std::optional<storage::RepositoryError> {
  auto tree_ids_or_error = CollectDocumentTreeIds(repository, root_id);
  if (std::holds_alternative<storage::RepositoryError>(tree_ids_or_error)) {
    return std::get<storage::RepositoryError>(std::move(tree_ids_or_error));
  }
  const auto& tree_ids = std::get<std::vector<std::string>>(tree_ids_or_error);

  for (const auto& id : tree_ids) {
    auto loaded = repository->LoadDocument(id);
    if (!loaded.document || !loaded.document->metadata.trashed_at) {
      continue;
    }
    loaded.document->metadata.trashed_at = std::nullopt;
    auto save_result = repository->SaveDocument(*loaded.document);
    if (save_result.error) {
      return save_result.error;
    }
  }
  return std::nullopt;
}

}  // namespace

QEditorBridge::QEditorBridge(QObject* parent) : QObject(parent) {}

void QEditorBridge::SetRepository(std::shared_ptr<storage::LocalDocumentRepository> repository) {
  repository_ = std::move(repository);
}

void QEditorBridge::SetSyncStateProvider(const sync::SyncStateProvider* provider) {
  sync_state_provider_ = provider;
}

void QEditorBridge::SetPendingDocumentAccess(bool editable, QString lock_owner,
                                             QString access_message) {
  pending_document_editable_ = editable;
  pending_lock_owner_ = std::move(lock_owner);
  pending_access_message_ = std::move(access_message);
}

void QEditorBridge::SetCurrentDocumentAccess(bool editable, QString lock_owner,
                                             QString access_message) {
  current_document_editable_ = editable;
  current_lock_owner_ = std::move(lock_owner);
  current_access_message_ = std::move(access_message);
  emit documentAccessChanged(current_document_editable_, current_lock_owner_,
                             current_access_message_);
}

void QEditorBridge::SetCurrentDocumentConflicted(bool has_conflict) {
  current_document_has_conflict_ = has_conflict;
}

void QEditorBridge::SetCurrentAuthorId(QString author_id) {
  current_author_id_ = std::move(author_id);
}

void QEditorBridge::SetCurrentAuthorDisplayName(QString author_display_name) {
  current_author_display_name_ = std::move(author_display_name);
}

void QEditorBridge::SetCurrentWorkspaceId(QString workspace_id) {
  current_workspace_id_ = NormalizeWorkspaceId(std::move(workspace_id));
  ClearCurrentDocumentSelection();
}

void QEditorBridge::RequestOpenDocument(const QString& page_id) {
  emit documentOpenRequested(page_id);
}

void QEditorBridge::StashPendingMarkdownImport(const QString& page_id,
                                               const QString& markdown_text) {
  pending_markdown_imports_.insert(page_id, markdown_text);
}

void QEditorBridge::ClearCurrentDocumentSelection() {
  current_page_id_.clear();
  current_page_kind_ = document::DocumentKind::kWikiPage;
  current_document_editable_ = true;
  current_document_has_conflict_ = false;
  current_lock_owner_.clear();
  current_access_message_.clear();
  emit documentSelectionCleared();
}

QVariantMap QEditorBridge::getBridgeInfo() {
  return SuccessResponse(
      BridgeInfo(ai_features_enabled_, ai_autocomplete_enabled_, ai_inline_suggestions_enabled_));
}

QVariantMap QEditorBridge::getInitialDocument() {
  return SuccessResponse(QVariantList{});
}

QVariantMap QEditorBridge::listDocumentsInWorkspace(const QString& workspace_id) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }

  const auto normalized_workspace_id = NormalizeWorkspaceId(workspace_id);
  auto result = repository_->ListDocuments();
  if (result.error) {
    return ErrorResponse(QStringLiteral("list_failed"),
                         QString::fromStdString(result.error->message));
  }

  auto documents = DocumentSummariesToVariant(result.documents, normalized_workspace_id);
  if (documents.empty()) {
    const auto has_existing_workspace_document =
        std::ranges::any_of(result.documents, [&](const storage::DocumentSummary& document) {
          return QString::fromStdString(EffectiveWorkspaceId(document.workspace_id)) ==
                 normalized_workspace_id;
        });

    // A workspace may legitimately have no live documents: its last document can be in the
    // trash. This also covers workspaces created before workspace-root records were introduced.
    // In either case, return an empty list so the UI clears the tree rather than creating a
    // replacement Welcome page.
    if (has_existing_workspace_document ||
        repository_->LoadWorkspaceRoot(normalized_workspace_id.toStdString()).has_value()) {
      return SuccessResponse(QVariantList{});
    }

    const bool should_create_welcome =
        sync_state_provider_ == nullptr ||
        sync_state_provider_->ShouldCreateSyntheticWelcomePage(normalized_workspace_id);
    const bool sync_expected =
        repository_->SupportsSync() && sync_state_provider_ != nullptr &&
        sync_state_provider_->ShouldExpectRemoteDocuments(normalized_workspace_id);
    if (sync_expected) {
      spdlog::info(
          "Workspace '{}' is empty locally, but remote sync is expected; skipping welcome creation",
          normalized_workspace_id.toStdString());
      return SuccessResponse(QVariantList{});
    }

    if (!should_create_welcome) {
      spdlog::info(
          "Workspace '{}' is empty locally and synthetic welcome creation is suppressed while sync "
          "mode is active",
          normalized_workspace_id.toStdString());
      return SuccessResponse(QVariantList{});
    }

    spdlog::info(
        "Workspace '{}' is empty locally and no remote sync is expected; creating local welcome "
        "page",
        normalized_workspace_id.toStdString());
    auto welcome = MakeWelcomeRecord(normalized_workspace_id, current_author_id_);
    const auto save_result = repository_->SaveDocument(welcome);
    if (save_result.error) {
      return ErrorResponse(QStringLiteral("default_page_failed"),
                           QString::fromStdString(save_result.error->message));
    }

    // Materialize a local workspace root/meta record so this workspace is
    // treated as a real, fact-proven entity (not just an id inferred from a
    // channel list), consistent with synced workspaces that gain their root
    // document via replication. For a purely local-only workspace this root
    // is created immediately since there is no remote pull to wait for.
    if (!repository_->LoadWorkspaceRoot(normalized_workspace_id.toStdString()).has_value()) {
      const auto workspace_root_result =
          repository_->SaveWorkspaceRoot(storage::WorkspaceRootRecord{
              .workspace_id = normalized_workspace_id.toStdString(),
              .title = normalized_workspace_id.toStdString(),
              .created_at = CurrentUtcTimestamp(),
              .schema_version = 1,
          });
      if (workspace_root_result.error) {
        spdlog::warn("Failed to materialize local workspace root for '{}': {}",
                     normalized_workspace_id.toStdString(), workspace_root_result.error->message);
      }
    }

    documents = DocumentSummariesToVariant(
        std::vector<storage::DocumentSummary>{
            storage::DocumentSummaryFromMetadata(welcome.metadata)},
        normalized_workspace_id);
  }

  return SuccessResponse(documents);
}

QVariantMap QEditorBridge::listDocuments() {
  return listDocumentsInWorkspace(current_workspace_id_);
}

QVariantMap QEditorBridge::createDocumentInWorkspace(const QString& workspace_id,
                                                     const QString& kind) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }

  auto record =
      MakeNewDocumentRecord(std::nullopt, 0, NormalizeWorkspaceId(workspace_id), current_author_id_,
                            document::DocumentKindFromKey(kind.toStdString()));
  const auto save_result = repository_->SaveDocument(record);
  if (save_result.error) {
    return ErrorResponse(QStringLiteral("create_failed"),
                         QString::fromStdString(save_result.error->message));
  }
  SeedDefaultPropertiesForNewDocument(repository_, record.metadata,
                                      current_author_display_name_.toStdString());

  return SuccessResponse(MetadataToVariant(record.metadata));
}

QVariantMap QEditorBridge::createDocument() {
  return createDocumentInWorkspace(
      current_workspace_id_,
      QString::fromStdString(document::ToDocumentKindKey(document::DocumentKind::kWikiPage)));
}

QVariantMap QEditorBridge::createChildDocumentInWorkspace(const QString& workspace_id,
                                                          const QString& parent_id,
                                                          const QString& kind) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }

  if (parent_id.isEmpty()) {
    return ErrorResponse(QStringLiteral("invalid_parent"),
                         QStringLiteral("Parent document id is required."));
  }

  const auto normalized_workspace_id = NormalizeWorkspaceId(workspace_id);
  const auto sort_order = NextChildSortOrder(repository_, parent_id.toStdString());
  auto parent_loaded = repository_->LoadDocument(parent_id.toStdString());
  if (!parent_loaded.document) {
    return ErrorResponse(QStringLiteral("invalid_parent"),
                         QStringLiteral("Parent document was not found."));
  }
  if (NormalizeWorkspaceId(QString::fromStdString(EffectiveWorkspaceId(
          parent_loaded.document->metadata.workspace_id))) != normalized_workspace_id) {
    return ErrorResponse(QStringLiteral("invalid_parent"),
                         QStringLiteral("Parent document belongs to another workspace."));
  }

  auto record =
      MakeNewDocumentRecord(parent_id.toStdString(), sort_order, normalized_workspace_id,
                            current_author_id_, document::DocumentKindFromKey(kind.toStdString()));
  const auto save_result = repository_->SaveDocument(record);
  if (save_result.error) {
    return ErrorResponse(QStringLiteral("create_failed"),
                         QString::fromStdString(save_result.error->message));
  }
  SeedDefaultPropertiesForNewDocument(repository_, record.metadata,
                                      current_author_display_name_.toStdString());

  return SuccessResponse(MetadataToVariant(record.metadata));
}

QVariantMap QEditorBridge::createChildDocument(const QString& parent_id, const QString& kind) {
  return createChildDocumentInWorkspace(current_workspace_id_, parent_id, kind);
}

QVariantMap QEditorBridge::SeedNewDocumentRawContent(const QString& page_id,
                                                     const QString& raw_content) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }

  auto loaded = repository_->LoadDocument(page_id.toStdString());
  if (!loaded.document) {
    return ErrorResponse(QStringLiteral("not_found"), QStringLiteral("Document was not found."));
  }

  auto record = *loaded.document;
  const auto validation = document::DocumentValidator::ParseAndValidateSnapshot(
      raw_content.toUtf8(), record.metadata.kind);
  if (validation.error) {
    return ErrorResponse(ToQString(document::ToString(validation.error->code)),
                         QString::fromStdString(validation.error->message));
  }

  ApplyDocumentMutationAudit(record.metadata, current_author_id_);
  record.raw_snapshot_json = validation.raw_snapshot_json;

  const auto save_result = repository_->SaveDocument(record);
  if (save_result.error) {
    return ErrorResponse(QStringLiteral("save_failed"),
                         QString::fromStdString(save_result.error->message));
  }

  return SuccessResponse(QVariant{});
}

std::optional<QVariantMap> QEditorBridge::RejectIfCurrentDocumentLocked(
    const QString& page_id) const {
  if (page_id != current_page_id_ || current_document_editable_) {
    return std::nullopt;
  }
  return ErrorResponse(QStringLiteral("document_read_only"),
                       current_access_message_.isEmpty() ? QStringLiteral("Document is read-only.")
                                                         : current_access_message_);
}

std::optional<QVariantMap> QEditorBridge::RejectIfCurrentDocumentConflicted(
    const QString& page_id) const {
  if (page_id != current_page_id_ || !current_document_has_conflict_) {
    return std::nullopt;
  }
  return ErrorResponse(
      QStringLiteral("document_read_only"),
      QStringLiteral("Document has an unresolved sync conflict. Resolve it before editing."));
}

QVariantMap QEditorBridge::renameDocument(const QString& page_id, const QString& title) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }

  if (page_id.isEmpty()) {
    return ErrorResponse(QStringLiteral("invalid_document"),
                         QStringLiteral("Document id is required."));
  }

  const auto trimmed_title = title.trimmed();
  if (trimmed_title.isEmpty()) {
    return ErrorResponse(QStringLiteral("invalid_title"),
                         QStringLiteral("Document title cannot be empty."));
  }

  if (auto lock_error = RejectIfCurrentDocumentLocked(page_id)) {
    return std::move(*lock_error);
  }
  if (auto conflict_error = RejectIfCurrentDocumentConflicted(page_id)) {
    return std::move(*conflict_error);
  }

  auto loaded_or_error = LoadDocumentRecord(repository_, page_id, current_workspace_id_);
  if (std::holds_alternative<QVariantMap>(loaded_or_error)) {
    return std::get<QVariantMap>(std::move(loaded_or_error));
  }

  auto record = std::move(std::get<storage::DocumentRecord>(loaded_or_error));
  record.metadata.title = trimmed_title.toStdString();
  ApplyDocumentMutationAudit(record.metadata, current_author_id_);
  record.snapshot.title = record.metadata.title;

  auto blocks_or_error = ExtractBlocks(QByteArray::fromStdString(record.raw_snapshot_json));
  if (std::holds_alternative<QString>(blocks_or_error)) {
    return ErrorResponse(QStringLiteral("invalid_stored_snapshot"),
                         std::get<QString>(blocks_or_error));
  }

  const auto blocks = std::get<QJsonArray>(std::move(blocks_or_error));
  const auto raw_snapshot_json =
      MakeDocumentSnapshotJson(record.metadata.id, record.metadata.title, blocks);
  record.raw_snapshot_json = std::string(raw_snapshot_json.constData(),
                                         static_cast<std::size_t>(raw_snapshot_json.size()));

  const auto save_result = repository_->SaveDocument(record);
  if (save_result.error) {
    return ErrorResponse(QStringLiteral("rename_failed"),
                         QString::fromStdString(save_result.error->message));
  }

  return SuccessResponse(MetadataToVariant(record.metadata));
}

QVariantMap QEditorBridge::updateDocumentPlacement(const QString& page_id, const QString& parent_id,
                                                   bool has_parent_id, int sort_order) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }

  if (auto lock_error = RejectIfCurrentDocumentLocked(page_id)) {
    return std::move(*lock_error);
  }
  if (auto conflict_error = RejectIfCurrentDocumentConflicted(page_id)) {
    return std::move(*conflict_error);
  }

  auto loaded_or_error = LoadDocumentRecord(repository_, page_id, current_workspace_id_);
  if (std::holds_alternative<QVariantMap>(loaded_or_error)) {
    return std::get<QVariantMap>(std::move(loaded_or_error));
  }

  auto record = std::move(std::get<storage::DocumentRecord>(loaded_or_error));
  record.metadata.parent_id =
      has_parent_id ? std::make_optional(parent_id.toStdString()) : std::nullopt;
  record.metadata.sort_order = sort_order;
  ApplyDocumentMutationAudit(record.metadata, current_author_id_);

  auto save_result = repository_->SaveDocument(record);
  if (save_result.error) {
    return ErrorResponse(QStringLiteral("move_failed"),
                         QString::fromStdString(save_result.error->message));
  }

  return SuccessResponse(MetadataToVariant(record.metadata));
}

// Issue #165: "Delete page" now soft-deletes (moves the page and its descendants to the trash)
// instead of removing them outright -- see permanentlyDeleteDocument()/emptyTrash() below for
// the irreversible operation, and restoreDocument()/listTrash() for undoing this.
QVariantMap QEditorBridge::deleteDocument(const QString& page_id) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }
  if (page_id.isEmpty()) {
    return ErrorResponse(QStringLiteral("invalid_document"),
                         QStringLiteral("Document id is required."));
  }

  if (auto lock_error = RejectIfCurrentDocumentLocked(page_id)) {
    return std::move(*lock_error);
  }
  if (auto conflict_error = RejectIfCurrentDocumentConflicted(page_id)) {
    return std::move(*conflict_error);
  }

  auto loaded_or_error = LoadDocumentRecord(repository_, page_id, current_workspace_id_);
  if (std::holds_alternative<QVariantMap>(loaded_or_error)) {
    return std::get<QVariantMap>(std::move(loaded_or_error));
  }

  if (const auto error =
          TrashDocumentTree(repository_, page_id.toStdString(), CurrentUtcTimestamp())) {
    return ErrorResponse(QStringLiteral("delete_failed"), QString::fromStdString(error->message));
  }

  if (current_page_id_ == page_id) {
    current_page_id_.clear();
  }
  return SuccessResponse(QVariant{});
}

QVariantMap QEditorBridge::restoreDocument(const QString& page_id) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }
  if (page_id.isEmpty()) {
    return ErrorResponse(QStringLiteral("invalid_document"),
                         QStringLiteral("Document id is required."));
  }

  auto loaded_or_error = LoadDocumentRecord(repository_, page_id, current_workspace_id_);
  if (std::holds_alternative<QVariantMap>(loaded_or_error)) {
    return std::get<QVariantMap>(std::move(loaded_or_error));
  }

  if (const auto error = RestoreDocumentTree(repository_, page_id.toStdString())) {
    return ErrorResponse(QStringLiteral("restore_failed"), QString::fromStdString(error->message));
  }
  return SuccessResponse(QVariant{});
}

QVariantMap QEditorBridge::permanentlyDeleteDocument(const QString& page_id) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }
  if (page_id.isEmpty()) {
    return ErrorResponse(QStringLiteral("invalid_document"),
                         QStringLiteral("Document id is required."));
  }

  auto loaded_or_error = LoadDocumentRecord(repository_, page_id, current_workspace_id_);
  if (std::holds_alternative<QVariantMap>(loaded_or_error)) {
    return std::get<QVariantMap>(std::move(loaded_or_error));
  }

  if (const auto error = PermanentlyDeleteDocumentTree(repository_, page_id.toStdString())) {
    return ErrorResponse(QStringLiteral("delete_failed"), QString::fromStdString(error->message));
  }

  if (current_page_id_ == page_id) {
    current_page_id_.clear();
  }
  return SuccessResponse(QVariant{});
}

QVariantMap QEditorBridge::listTrash() {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }

  auto result = repository_->ListDocuments();
  if (result.error) {
    return ErrorResponse(QStringLiteral("list_failed"),
                         QString::fromStdString(result.error->message));
  }

  return SuccessResponse(DocumentSummariesToVariant(result.documents, current_workspace_id_,
                                                    TrashFilter::kOnlyTrashed));
}

QVariantMap QEditorBridge::emptyTrash() {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }

  auto result = repository_->ListDocuments();
  if (result.error) {
    return ErrorResponse(QStringLiteral("list_failed"),
                         QString::fromStdString(result.error->message));
  }

  for (const auto& document : result.documents) {
    const auto workspace_id = QString::fromStdString(EffectiveWorkspaceId(document.workspace_id));
    if (workspace_id != current_workspace_id_ || !document.trashed_at) {
      continue;
    }
    auto delete_result = repository_->DeleteDocument(document.id);
    if (delete_result.error) {
      return ErrorResponse(QStringLiteral("delete_failed"),
                           QString::fromStdString(delete_result.error->message));
    }
    if (current_page_id_.toStdString() == document.id) {
      current_page_id_.clear();
    }
  }
  return SuccessResponse(QVariant{});
}

QVariantMap QEditorBridge::loadDocument(const QString& page_id) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }

  auto result = repository_->LoadDocument(page_id.toStdString());
  if (!result.document) {
    return ErrorResponse(
        QStringLiteral("load_failed"),
        QString::fromStdString(result.error ? result.error->message : "Document was not found."));
  }
  if (NormalizeWorkspaceId(QString::fromStdString(
          EffectiveWorkspaceId(result.document->metadata.workspace_id))) != current_workspace_id_) {
    return ErrorResponse(QStringLiteral("workspace_mismatch"),
                         QStringLiteral("Document belongs to another workspace."));
  }

  const auto kind = result.document->metadata.kind;

  // "blocks" only means anything for kWikiPage (BlockNote's block array). The other kinds
  // (nbformat/Excalidraw, #52/#53) don't have blocks at all — their renderer instead reads the
  // raw stored snapshot JSON verbatim via "rawContent" below, so skip the block-array
  // extraction (and its "does not contain a block array" error) entirely for them.
  QVariantList blocks_variant;
  QString raw_content;
  if (kind == document::DocumentKind::kWikiPage) {
    auto blocks = BlocksFromRawSnapshotJson(result.document->raw_snapshot_json);
    if (std::holds_alternative<QString>(blocks)) {
      return ErrorResponse(QStringLiteral("invalid_stored_snapshot"), std::get<QString>(blocks));
    }
    blocks_variant = std::get<QVariantList>(std::move(blocks));
    spdlog::info("[DEBUG-mmd-reopen] Bridge opened snapshot: id={}, bytes={}, blocks={}",
                 page_id.toStdString(), result.document->raw_snapshot_json.size(),
                 blocks_variant.size());
  } else {
    // Non-wikiPage kinds (nbformat/Excalidraw, #52/#53) don't fit the BlockNote block-array
    // shape; hand the raw stored JSON to the frontend as-is via `rawContent` instead, and leave
    // `blocks` empty for LoadedDocument.blocks' array type.
    raw_content = QString::fromStdString(result.document->raw_snapshot_json);
  }

  current_page_id_ = page_id;
  current_page_kind_ = kind;
  current_document_editable_ = pending_document_editable_;
  current_document_has_conflict_ = false;
  current_lock_owner_ = pending_lock_owner_;
  current_access_message_ = pending_access_message_;
  auto response = MetadataToVariant(result.document->metadata);
  response.insert(QStringLiteral("blocks"), blocks_variant);
  if (kind != document::DocumentKind::kWikiPage) {
    response.insert(QStringLiteral("rawContent"), raw_content);
  }
  response.insert(QStringLiteral("editable"), current_document_editable_);
  response.insert(QStringLiteral("lockOwner"), current_lock_owner_);
  response.insert(QStringLiteral("accessMessage"), current_access_message_);
  return SuccessResponse(response);
}

QVariantMap QEditorBridge::openDocument(const QString& page_id) {
  const auto response = loadDocument(page_id);
  if (!response.value(QStringLiteral("ok")).toBool()) {
    const auto error = response.value(QStringLiteral("error")).toMap();
    emit documentLoadFailed(page_id, error.value(QStringLiteral("message")).toString());
    return response;
  }

  auto loaded_document = response.value(QStringLiteral("result")).toMap();
  const auto pending_markdown = pending_markdown_imports_.take(page_id);
  if (!pending_markdown.isEmpty()) {
    loaded_document.insert(QStringLiteral("pendingMarkdownImport"), pending_markdown);
  }
  emit documentLoaded(loaded_document);
  emit documentAccessChanged(current_document_editable_, current_lock_owner_,
                             current_access_message_);
  return response;
}

QVariantMap QEditorBridge::listPropertyDefinitions(const QString& workspace_id) {
  if (!repository_)
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  const auto workspace = NormalizeWorkspaceId(workspace_id);
  const auto result = repository_->ListPropertyDefinitions(workspace.toStdString());
  if (result.error)
    return ErrorResponse(QStringLiteral("list_properties_failed"),
                         QString::fromStdString(result.error->message));
  QVariantList definitions;
  for (const auto& definition : result.definitions)
    definitions.append(PropertyDefinitionToVariant(definition));
  return SuccessResponse(definitions);
}

QVariantMap QEditorBridge::savePropertyDefinition(const QVariantMap& input) {
  if (!repository_)
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  auto definition = PropertyDefinitionFromVariant(
      input, NormalizeWorkspaceId(current_workspace_id_), current_author_id_);
  if (!definition.id.empty()) {
    const auto existing = repository_->ListPropertyDefinitions(definition.workspace_id);
    if (existing.error)
      return ErrorResponse(QStringLiteral("list_properties_failed"),
                           QString::fromStdString(existing.error->message));
    const auto found = std::ranges::find_if(
        existing.definitions, [&](const auto& item) { return item.id == definition.id; });
    if (found != existing.definitions.end()) {
      definition.audit.created_at = found->audit.created_at;
      definition.audit.created_by = found->audit.created_by;
      definition.audit.updated_at = CurrentUtcTimestamp();
      definition.audit.updated_by = EffectiveAuthorId(current_author_id_);
    }
  }
  if (definition.id.empty())
    definition.id = GenerateUuidString();
  const auto result = repository_->SavePropertyDefinition(definition);
  if (result.error)
    return ErrorResponse(QStringLiteral("save_property_failed"),
                         QString::fromStdString(result.error->message));
  emit propertiesChanged();
  return SuccessResponse(PropertyDefinitionToVariant(definition));
}

QVariantMap QEditorBridge::retirePropertyDefinition(const QString& definition_id) {
  if (!repository_)
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  const auto workspace = NormalizeWorkspaceId(current_workspace_id_);
  auto result = repository_->ListPropertyDefinitions(workspace.toStdString());
  if (result.error)
    return ErrorResponse(QStringLiteral("list_properties_failed"),
                         QString::fromStdString(result.error->message));
  const auto found = std::ranges::find_if(result.definitions, [&](const auto& definition) {
    return QString::fromStdString(definition.id) == definition_id;
  });
  if (found == result.definitions.end())
    return ErrorResponse(QStringLiteral("not_found"),
                         QStringLiteral("Property definition was not found."));
  auto definition = *found;
  definition.state = knowledge::RecordState::kRetired;
  definition.audit.updated_at = CurrentUtcTimestamp();
  definition.audit.updated_by = EffectiveAuthorId(current_author_id_);
  const auto save_result = repository_->SavePropertyDefinition(definition);
  if (save_result.error)
    return ErrorResponse(QStringLiteral("retire_property_failed"),
                         QString::fromStdString(save_result.error->message));
  emit propertiesChanged();
  return SuccessResponse(PropertyDefinitionToVariant(definition));
}

QVariantMap QEditorBridge::listPagePropertyValues(const QString& workspace_id,
                                                  const QString& page_id) {
  if (!repository_)
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  const auto result = repository_->ListPagePropertyValues(
      NormalizeWorkspaceId(workspace_id).toStdString(), page_id.toStdString());
  if (result.error)
    return ErrorResponse(QStringLiteral("list_page_properties_failed"),
                         QString::fromStdString(result.error->message));
  QVariantList values;
  for (const auto& value : result.values)
    values.append(PagePropertyValueToVariant(value));
  return SuccessResponse(values);
}

QVariantMap QEditorBridge::savePagePropertyValue(const QVariantMap& input) {
  if (!repository_)
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  const auto workspace = NormalizeWorkspaceId(current_workspace_id_);
  const auto values = input.value(QStringLiteral("values")).toStringList();
  const auto now = CurrentUtcTimestamp();
  knowledge::PagePropertyValue value{
      .id = input.value(QStringLiteral("id")).toString().toStdString(),
      .workspace_id = workspace.toStdString(),
      .page_id = input.value(QStringLiteral("pageId")).toString().toStdString(),
      .property_definition_id =
          input.value(QStringLiteral("propertyDefinitionId")).toString().toStdString(),
      .values =
          [&values] {
            std::vector<std::string> result;
            for (const auto& item : values)
              result.push_back(item.toStdString());
            return result;
          }(),
      .audit = {.created_at = now,
                .updated_at = now,
                .created_by = EffectiveAuthorId(current_author_id_),
                .updated_by = EffectiveAuthorId(current_author_id_)}};
  if (value.id.empty())
    value.id = GenerateUuidString();
  if (!input.value(QStringLiteral("id")).toString().isEmpty()) {
    const auto existing = repository_->ListPagePropertyValues(value.workspace_id, value.page_id);
    if (existing.error)
      return ErrorResponse(QStringLiteral("list_page_properties_failed"),
                           QString::fromStdString(existing.error->message));
    const auto found = std::ranges::find_if(existing.values,
                                            [&](const auto& item) { return item.id == value.id; });
    if (found != existing.values.end()) {
      value.audit.created_at = found->audit.created_at;
      value.audit.created_by = found->audit.created_by;
      value.audit.updated_at = CurrentUtcTimestamp();
      value.audit.updated_by = EffectiveAuthorId(current_author_id_);
    }
  }
  const auto result = repository_->SavePagePropertyValue(value);
  if (result.error)
    return ErrorResponse(QStringLiteral("save_page_property_failed"),
                         QString::fromStdString(result.error->message));
  emit propertiesChanged();
  return SuccessResponse(PagePropertyValueToVariant(value));
}

QVariantMap QEditorBridge::deletePagePropertyValue(const QString& value_id) {
  if (!repository_)
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  const auto result = repository_->DeletePagePropertyValue(value_id.toStdString());
  if (result.error)
    return ErrorResponse(QStringLiteral("delete_page_property_failed"),
                         QString::fromStdString(result.error->message));
  emit propertiesChanged();
  return SuccessResponse(QVariant{});
}

QVariantMap QEditorBridge::updateSnapshot(const QString& page_id, const QString& snapshot_json) {
  if (current_page_id_.isEmpty()) {
    return ErrorResponse(QStringLiteral("no_document_selected"),
                         QStringLiteral("No document is selected."));
  }

  // The caller (JS) captured page_id at the time it decided to save, but the save may reach
  // here after an intervening document switch (debounced timers, overlapping async open
  // chains). Silently applying it would corrupt whatever document happens to be open now, with
  // no way to distinguish that from a legitimate write — see the header doc comment.
  if (page_id != current_page_id_) {
    return ErrorResponse(QStringLiteral("stale_document"),
                         QStringLiteral("Snapshot targets a document that is no longer open."));
  }

  if (!current_document_editable_) {
    emit saveStatusChanged(current_page_id_, false,
                           current_access_message_.isEmpty()
                               ? QStringLiteral("Document is read-only.")
                               : current_access_message_);
    return ErrorResponse(QStringLiteral("document_read_only"),
                         current_access_message_.isEmpty()
                             ? QStringLiteral("Document is read-only.")
                             : current_access_message_);
  }

  if (current_document_has_conflict_) {
    const auto message =
        QStringLiteral("Document has an unresolved sync conflict. Resolve it before editing.");
    emit saveStatusChanged(current_page_id_, false, message);
    return ErrorResponse(QStringLiteral("document_read_only"), message);
  }

  emit saveStatusChanged(current_page_id_, true, QStringLiteral("Saving..."));

  const auto snapshot_bytes = snapshot_json.toUtf8();
  const auto validation =
      document::DocumentValidator::ParseAndValidateSnapshot(snapshot_bytes, current_page_kind_);
  if (validation.error) {
    spdlog::warn("editor snapshot rejected: {}: {}", document::ToString(validation.error->code),
                 validation.error->message);
    emit saveStatusChanged(current_page_id_, false,
                           QString::fromStdString(validation.error->message));
    return ErrorResponse(ToQString(document::ToString(validation.error->code)),
                         QString::fromStdString(validation.error->message));
  }

  const bool is_wiki_page = current_page_kind_ == document::DocumentKind::kWikiPage;
  if (is_wiki_page) {
    spdlog::info("editor snapshot received: bytes={}, blocks={}", snapshot_bytes.size(),
                 validation.document->blocks.size());
    spdlog::info("[DEBUG-mmd-reopen] Bridge saving snapshot: id={}, bytes={}, blocks={}",
                 current_page_id_.toStdString(), snapshot_bytes.size(),
                 validation.document->blocks.size());
  } else {
    spdlog::info("editor snapshot received: bytes={}, kind={}", snapshot_bytes.size(),
                 document::ToDocumentKindKey(current_page_kind_));
  }

  // Save to repository if available
  if (repository_) {
    // Issue #166: kept so a revision of the pre-edit content can be recorded below, once the
    // new content has actually saved successfully.
    auto previous = repository_->LoadDocument(current_page_id_.toStdString());

    document::PageMetadata base_metadata;
    if (previous.document) {
      base_metadata = previous.document->metadata;
    }
    base_metadata.id = current_page_id_.toStdString();

    auto built = BuildDocumentRecordFromSnapshot(std::move(base_metadata), current_page_kind_,
                                                 snapshot_bytes, current_author_id_);
    if (!built.record) {
      // Validation already passed above, so this can only be the wiki-page ExtractBlocks()
      // re-check tripping (defensive, should be unreachable in practice).
      return ErrorResponse(QStringLiteral("invalid_root"),
                           QString::fromStdString(built.error->message));
    }
    auto record = std::move(*built.record);

    auto save_result = repository_->SaveDocument(record);
    if (save_result.error) {
      spdlog::error("Failed to save document: {}", save_result.error->message);
      emit saveStatusChanged(current_page_id_, false,
                             QString::fromStdString(save_result.error->message));
      return ErrorResponse(QStringLiteral("save_failed"),
                           QString::fromStdString(save_result.error->message));
    }

    spdlog::info("Document saved successfully: id={}", record.metadata.id);
    emit saveStatusChanged(current_page_id_, true, QStringLiteral("Saved"));

    // Issue #166: record the content that just got overwritten as a revision, so it can be
    // recovered later -- but only when it actually changed, so autosave firing with no real
    // edits doesn't spam identical revisions.
    if (previous.document && previous.document->raw_snapshot_json != record.raw_snapshot_json) {
      RecordDocumentRevision(*repository_, *previous.document);
    }
  } else {
    spdlog::warn("No repository set, skipping save");
  }

  return SuccessResponse(QVariant{});
}

QVariantMap QEditorBridge::listDocumentRevisions(const QString& page_id) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }
  if (page_id.isEmpty()) {
    return ErrorResponse(QStringLiteral("invalid_document"),
                         QStringLiteral("Document id is required."));
  }

  auto result = repository_->ListDocumentRevisions(page_id.toStdString());
  if (result.error) {
    return ErrorResponse(QStringLiteral("list_failed"),
                         QString::fromStdString(result.error->message));
  }

  QVariantList revisions;
  for (const auto& revision : result.revisions) {
    revisions.append(QVariantMap{
        {QStringLiteral("id"), QString::fromStdString(revision.id)},
        {QStringLiteral("title"), QString::fromStdString(revision.title)},
        {QStringLiteral("savedAt"), QString::fromStdString(revision.saved_at)},
    });
  }
  return SuccessResponse(revisions);
}

QVariantMap QEditorBridge::restoreDocumentRevision(const QString& page_id,
                                                   const QString& revision_id) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }
  if (page_id.isEmpty() || revision_id.isEmpty()) {
    return ErrorResponse(QStringLiteral("invalid_document"),
                         QStringLiteral("Document id and revision id are required."));
  }

  if (auto lock_error = RejectIfCurrentDocumentLocked(page_id)) {
    return std::move(*lock_error);
  }
  if (auto conflict_error = RejectIfCurrentDocumentConflicted(page_id)) {
    return std::move(*conflict_error);
  }

  auto loaded_or_error = LoadDocumentRecord(repository_, page_id, current_workspace_id_);
  if (std::holds_alternative<QVariantMap>(loaded_or_error)) {
    return std::get<QVariantMap>(std::move(loaded_or_error));
  }
  auto current_document = std::get<storage::DocumentRecord>(std::move(loaded_or_error));

  auto revisions = repository_->ListDocumentRevisions(page_id.toStdString());
  if (revisions.error) {
    return ErrorResponse(QStringLiteral("list_failed"),
                         QString::fromStdString(revisions.error->message));
  }
  const auto target_revision_id = revision_id.toStdString();
  const auto target = std::ranges::find_if(
      revisions.revisions,
      [&target_revision_id](const auto& revision) { return revision.id == target_revision_id; });
  if (target == revisions.revisions.end()) {
    return ErrorResponse(QStringLiteral("revision_not_found"),
                         QStringLiteral("The requested revision no longer exists."));
  }

  // Issue #166: snapshot the current (about-to-be-overwritten) content as a new revision first,
  // so restoring a revision is itself undoable.
  RecordDocumentRevision(*repository_, current_document);

  auto built = BuildDocumentRecordFromSnapshot(
      current_document.metadata, current_document.metadata.kind,
      QByteArray::fromStdString(target->raw_snapshot_json), current_author_id_);
  if (!built.record) {
    return ErrorResponse(QStringLiteral("invalid_revision"),
                         QString::fromStdString(built.error->message));
  }

  auto save_result = repository_->SaveDocument(*built.record);
  if (save_result.error) {
    return ErrorResponse(QStringLiteral("save_failed"),
                         QString::fromStdString(save_result.error->message));
  }

  return SuccessResponse(MetadataToVariant(built.record->metadata));
}

QVariantMap QEditorBridge::exportTextToFile(const QString& suggested_file_name,
                                            const QString& name_filter, const QString& content) {
  auto* parent_widget = qobject_cast<QWidget*>(parent());
  const auto path = QFileDialog::getSaveFileName(parent_widget, QStringLiteral("Export"),
                                                 suggested_file_name, name_filter);
  if (path.isEmpty()) {
    return ErrorResponse(QStringLiteral("cancelled"), QStringLiteral("Export was cancelled."));
  }

  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    spdlog::warn("Failed to open file for export: {}: {}", path.toStdString(),
                 file.errorString().toStdString());
    return ErrorResponse(QStringLiteral("write_failed"), file.errorString());
  }

  const auto bytes = content.toUtf8();
  if (file.write(bytes) != bytes.size()) {
    spdlog::warn("Failed to write exported file: {}: {}", path.toStdString(),
                 file.errorString().toStdString());
    return ErrorResponse(QStringLiteral("write_failed"), file.errorString());
  }
  file.close();

  spdlog::info("Exported document content to file: {}", path.toStdString());
  return SuccessResponse(QVariantMap{
      {QStringLiteral("path"), path},
      {QStringLiteral("fileName"), QFileInfo(path).fileName()},
  });
}

QVariantMap QEditorBridge::importTextFromFile(const QString& name_filter) {
  auto* parent_widget = qobject_cast<QWidget*>(parent());
  const auto path =
      QFileDialog::getOpenFileName(parent_widget, QStringLiteral("Import"), QString{}, name_filter);
  if (path.isEmpty()) {
    return ErrorResponse(QStringLiteral("cancelled"), QStringLiteral("Import was cancelled."));
  }

  QFile file(path);
  if (!file.open(QIODevice::ReadOnly)) {
    spdlog::warn("Failed to open file for import: {}: {}", path.toStdString(),
                 file.errorString().toStdString());
    return ErrorResponse(QStringLiteral("read_failed"), file.errorString());
  }

  const auto content = QString::fromUtf8(file.readAll());
  file.close();

  spdlog::info("Imported document content from file: {}", path.toStdString());
  return SuccessResponse(QVariantMap{
      {QStringLiteral("path"), path},
      {QStringLiteral("fileName"), QFileInfo(path).fileName()},
      {QStringLiteral("content"), content},
  });
}

QVariantMap QEditorBridge::beginAttachmentUpload(const QVariantMap& metadata) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }
  const auto size_bytes = metadata.value(QStringLiteral("sizeBytes")).toLongLong();
  if (size_bytes < 0) {
    return ErrorResponse(QStringLiteral("invalid_attachment"),
                         QStringLiteral("Attachment size must not be negative."));
  }
  storage::AttachmentMetadata attachment{
      .id = GenerateUuidString(),
      .workspace_id = current_workspace_id_.toStdString(),
      .filename = metadata.value(QStringLiteral("filename")).toString().toStdString(),
      .mime_type = metadata.value(QStringLiteral("mimeType")).toString().toStdString(),
      .size_bytes = static_cast<std::uint64_t>(size_bytes),
      .sha256 = {},
      .created_at = CurrentUtcTimestamp(),
      .created_by = current_author_id_.toStdString(),
  };
  if (const auto validation = storage::ValidateAttachmentMetadata(attachment); validation) {
    const auto code = attachment.size_bytes > storage::kMaxAttachmentSizeBytes
                          ? QStringLiteral("attachment_too_large")
                          : QStringLiteral("invalid_attachment");
    return ErrorResponse(code, QString::fromStdString(*validation));
  }
  const auto upload_id = QString::fromStdString(GenerateUuidString());
  pending_attachment_uploads_.insert(upload_id, PendingAttachmentUpload{
                                                    .metadata = std::move(attachment),
                                                    .bytes = {},
                                                });
  return SuccessResponse(QVariantMap{{QStringLiteral("uploadId"), upload_id}});
}

QVariantMap QEditorBridge::appendAttachmentChunk(const QString& upload_id,
                                                 const QString& base64_bytes) {
  const auto it = pending_attachment_uploads_.find(upload_id);
  if (it == pending_attachment_uploads_.end()) {
    return ErrorResponse(QStringLiteral("upload_not_found"),
                         QStringLiteral("Upload was not found."));
  }
  const auto bytes =
      QByteArray::fromBase64(base64_bytes.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
  if (bytes.isNull()) {
    pending_attachment_uploads_.erase(it);
    return ErrorResponse(QStringLiteral("invalid_attachment"),
                         QStringLiteral("Attachment chunk is not valid Base64."));
  }
  if (bytes.size() > kAttachmentUploadChunkSize) {
    pending_attachment_uploads_.erase(it);
    return ErrorResponse(QStringLiteral("invalid_attachment"),
                         QStringLiteral("Attachment chunk exceeds 256 KiB."));
  }
  if (bytes.size() > static_cast<qsizetype>(it->metadata.size_bytes) ||
      it->bytes.size() > static_cast<qsizetype>(it->metadata.size_bytes) - bytes.size()) {
    pending_attachment_uploads_.erase(it);
    return ErrorResponse(QStringLiteral("attachment_too_large"),
                         QStringLiteral("Attachment exceeds its declared size."));
  }
  it->bytes.append(bytes);
  return SuccessResponse(QVariant{});
}

QVariantMap QEditorBridge::completeAttachmentUpload(const QString& upload_id) {
  const auto it = pending_attachment_uploads_.find(upload_id);
  if (it == pending_attachment_uploads_.end()) {
    return ErrorResponse(QStringLiteral("upload_not_found"),
                         QStringLiteral("Upload was not found."));
  }
  auto upload = std::move(*it);
  pending_attachment_uploads_.erase(it);
  if (upload.bytes.size() != static_cast<qsizetype>(upload.metadata.size_bytes)) {
    return ErrorResponse(QStringLiteral("invalid_attachment"),
                         QStringLiteral("Attachment byte count does not match declared size."));
  }
  upload.metadata.sha256 =
      QCryptographicHash::hash(upload.bytes, QCryptographicHash::Sha256).toHex().toStdString();
  const auto attachment_id = QString::fromStdString(upload.metadata.id);
  const auto saved = repository_->SaveAttachment(storage::AttachmentData{
      .metadata = std::move(upload.metadata),
      .bytes = std::vector<std::uint8_t>(upload.bytes.begin(), upload.bytes.end()),
  });
  if (saved.error) {
    return ErrorResponse(QStringLiteral("attachment_save_failed"),
                         QString::fromStdString(saved.error->message));
  }
  return SuccessResponse(QVariantMap{
      {QStringLiteral("uri"),
       QString::fromStdString(storage::MakeAttachmentUri(attachment_id.toStdString()))},
      {QStringLiteral("attachmentId"), attachment_id},
  });
}

QVariantMap QEditorBridge::pasteClipboardAttachment() {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }

  const auto* mime_data = QGuiApplication::clipboard()->mimeData();
  if (mime_data == nullptr) {
    return ErrorResponse(QStringLiteral("clipboard_empty"), QStringLiteral("Clipboard is empty."));
  }

  QByteArray bytes;
  QString filename;
  QString mime_type;
  if (mime_data->hasImage()) {
    const auto image = qvariant_cast<QImage>(mime_data->imageData());
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    if (!image.save(&buffer, "PNG")) {
      return ErrorResponse(QStringLiteral("clipboard_read_failed"),
                           QStringLiteral("Could not read the clipboard image."));
    }
    filename = QStringLiteral("clipboard.png");
    mime_type = QStringLiteral("image/png");
  } else {
    // Some clipboard providers expose the encoded image but do not make it available through
    // QMimeData::hasImage()/imageData(). Prefer the raw image MIME payload in that case.
    const auto image_format = std::find_if(
        mime_data->formats().cbegin(), mime_data->formats().cend(),
        [](const QString& format) { return format.startsWith(QStringLiteral("image/")); });
    if (image_format != mime_data->formats().cend()) {
      bytes = mime_data->data(*image_format);
      mime_type = *image_format;
      const auto suffix = QMimeDatabase().mimeTypeForName(mime_type).preferredSuffix();
      filename =
          QStringLiteral("clipboard.%1").arg(suffix.isEmpty() ? QStringLiteral("bin") : suffix);
    }
  }

  if (bytes.isEmpty() && mime_type.isEmpty() && mime_data->hasUrls()) {
    const auto local_url = std::find_if(mime_data->urls().cbegin(), mime_data->urls().cend(),
                                        [](const QUrl& url) { return url.isLocalFile(); });
    if (local_url != mime_data->urls().cend()) {
      const QFileInfo file_info(local_url->toLocalFile());
      if (!file_info.isFile()) {
        return ErrorResponse(QStringLiteral("clipboard_read_failed"),
                             QStringLiteral("The clipboard file is not available."));
      }
      if (file_info.size() > static_cast<qint64>(storage::kMaxAttachmentSizeBytes)) {
        return ErrorResponse(QStringLiteral("attachment_too_large"),
                             QStringLiteral("Attachment exceeds the 25 MiB limit."));
      }
      QFile file(file_info.filePath());
      if (!file.open(QIODevice::ReadOnly)) {
        return ErrorResponse(QStringLiteral("clipboard_read_failed"), file.errorString());
      }
      bytes = file.readAll();
      filename = file_info.fileName();
      mime_type = QMimeDatabase().mimeTypeForFile(file_info).name();
    }
  }

  if (bytes.isEmpty() && mime_type.isEmpty()) {
    // File managers commonly publish copied files as text/uri-list. Parse it directly when
    // QMimeData::hasUrls() did not decode that format for us.
    const auto uri_data = mime_data->data(QStringLiteral("text/uri-list"));
    const auto uri_lines = uri_data.split('\n');
    const auto uri_line =
        std::find_if(uri_lines.cbegin(), uri_lines.cend(), [](const QByteArray& line) {
          const auto trimmed = line.trimmed();
          return !trimmed.isEmpty() && !trimmed.startsWith('#');
        });
    if (uri_line != uri_lines.cend()) {
      const QUrl local_url = QUrl::fromEncoded(uri_line->trimmed());
      if (local_url.isLocalFile()) {
        const QFileInfo file_info(local_url.toLocalFile());
        if (!file_info.isFile()) {
          return ErrorResponse(QStringLiteral("clipboard_read_failed"),
                               QStringLiteral("The clipboard file is not available."));
        }
        if (file_info.size() > static_cast<qint64>(storage::kMaxAttachmentSizeBytes)) {
          return ErrorResponse(QStringLiteral("attachment_too_large"),
                               QStringLiteral("Attachment exceeds the 25 MiB limit."));
        }
        QFile file(file_info.filePath());
        if (!file.open(QIODevice::ReadOnly)) {
          return ErrorResponse(QStringLiteral("clipboard_read_failed"), file.errorString());
        }
        bytes = file.readAll();
        filename = file_info.fileName();
        mime_type = QMimeDatabase().mimeTypeForFile(file_info).name();
      }
    }
  }

  if (bytes.isEmpty() && mime_type.isEmpty()) {
    return ErrorResponse(QStringLiteral("clipboard_unsupported"),
                         QStringLiteral("Clipboard does not contain an image or local file."));
  }

  if (bytes.size() > static_cast<qsizetype>(storage::kMaxAttachmentSizeBytes)) {
    return ErrorResponse(QStringLiteral("attachment_too_large"),
                         QStringLiteral("Attachment exceeds the 25 MiB limit."));
  }

  storage::AttachmentMetadata metadata{
      .id = GenerateUuidString(),
      .workspace_id = current_workspace_id_.toStdString(),
      .filename = filename.toStdString(),
      .mime_type = mime_type.toStdString(),
      .size_bytes = static_cast<std::uint64_t>(bytes.size()),
      .sha256 = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString(),
      .created_at = CurrentUtcTimestamp(),
      .created_by = current_author_id_.toStdString(),
  };
  if (const auto validation = storage::ValidateAttachmentMetadata(metadata); validation) {
    return ErrorResponse(QStringLiteral("invalid_attachment"), QString::fromStdString(*validation));
  }
  const auto attachment_id = QString::fromStdString(metadata.id);
  const auto saved = repository_->SaveAttachment(storage::AttachmentData{
      .metadata = std::move(metadata),
      .bytes = std::vector<std::uint8_t>(bytes.begin(), bytes.end()),
  });
  if (saved.error) {
    return ErrorResponse(QStringLiteral("attachment_save_failed"),
                         QString::fromStdString(saved.error->message));
  }
  return SuccessResponse(QVariantMap{
      {QStringLiteral("attachmentId"), attachment_id},
      {QStringLiteral("uri"),
       QString::fromStdString(storage::MakeAttachmentUri(attachment_id.toStdString()))},
      {QStringLiteral("filename"), filename},
      {QStringLiteral("mimeType"), mime_type},
      {QStringLiteral("sizeBytes"), bytes.size()},
  });
}

QVariantMap QEditorBridge::cancelAttachmentUpload(const QString& upload_id) {
  if (pending_attachment_uploads_.remove(upload_id) == 0) {
    return ErrorResponse(QStringLiteral("upload_not_found"),
                         QStringLiteral("Upload was not found."));
  }
  return SuccessResponse(QVariant{});
}

QVariantMap QEditorBridge::saveAttachmentToFile(const QString& attachment_id) {
  if (!repository_) {
    return ErrorResponse(QStringLiteral("repository_unavailable"),
                         QStringLiteral("Document repository is not configured."));
  }
  const auto loaded =
      repository_->LoadAttachment(attachment_id.toStdString(), current_workspace_id_.toStdString());
  if (loaded.error || !loaded.attachment) {
    return ErrorResponse(QStringLiteral("attachment_not_found"),
                         QStringLiteral("Attachment was not found in this workspace."));
  }
  auto* parent_widget = qobject_cast<QWidget*>(parent());
  const auto path =
      QFileDialog::getSaveFileName(parent_widget, QStringLiteral("Save attachment"),
                                   QString::fromStdString(loaded.attachment->metadata.filename));
  if (path.isEmpty()) {
    return ErrorResponse(QStringLiteral("cancelled"), QStringLiteral("Save was cancelled."));
  }
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly) ||
      file.write(reinterpret_cast<const char*>(loaded.attachment->bytes.data()),
                 static_cast<qint64>(loaded.attachment->bytes.size())) !=
          static_cast<qint64>(loaded.attachment->bytes.size()) ||
      !file.commit()) {
    return ErrorResponse(QStringLiteral("write_failed"), file.errorString());
  }
  return SuccessResponse(QVariantMap{
      {QStringLiteral("path"), path},
      {QStringLiteral("fileName"), QFileInfo(path).fileName()},
  });
}

void QEditorBridge::SetAiTransportConfig(bool backend_enabled, QString backend_base_url,
                                         QString backend_access_token) {
  ai_backend_enabled_ = backend_enabled;
  ai_backend_base_url_ = std::move(backend_base_url);
  ai_backend_access_token_ = std::move(backend_access_token);
}

void QEditorBridge::SetLocalAiProvider(QString base_url, QString model) {
  ai_local_base_url_ = std::move(base_url);
  ai_local_model_ = std::move(model);
}

void QEditorBridge::SetAiApiKeyStore(auth::AiApiKeyStore* key_store) {
  ai_api_key_store_ = key_store;
}

void QEditorBridge::SetAiFeatureFlags(bool features_enabled, bool autocomplete_enabled,
                                      bool inline_suggestions_enabled) {
  ai_features_enabled_ = features_enabled;
  ai_autocomplete_enabled_ = autocomplete_enabled;
  ai_inline_suggestions_enabled_ = inline_suggestions_enabled;
}

QString QEditorBridge::startAiRequest(const QString& prompt, const QString& context_text,
                                      const QString& mode, const QString& tool_name,
                                      const QString& tool_schema_json) {
  const auto request_id = QString::fromStdString(GenerateUuidString());

  if (ai_backend_enabled_ && !ai_backend_base_url_.isEmpty()) {
    // Server-mediated (default): forward to cppwiki_server, which holds the
    // provider key (ADR-012).
    StartServerMediatedAiRequest(request_id, prompt, context_text, mode, tool_name,
                                 tool_schema_json);
  } else if (ai_api_key_store_ != nullptr) {
    // Local-key fallback (ADR-012 addendum, serverless installs): read the
    // key from the OS keychain and call the provider directly from C++.
    StartLocalKeyAiRequest(request_id, prompt, context_text, mode, tool_name, tool_schema_json);
  } else {
    // Deferred emit so callers can subscribe to the returned request id
    // before the failure signal fires.
    QMetaObject::invokeMethod(
        this,
        [this, request_id]() {
          emit aiRequestFailed(request_id,
                               QStringLiteral("No AI backend configured and no local API key "
                                              "is set. Configure one in Settings > AI."));
        },
        Qt::QueuedConnection);
  }

  return request_id;
}

void QEditorBridge::StartServerMediatedAiRequest(const QString& request_id, const QString& prompt,
                                                 const QString& context_text, const QString& mode,
                                                 const QString& tool_name,
                                                 const QString& tool_schema_json) {
  QJsonObject body;
  body.insert(QStringLiteral("prompt"), prompt);
  body.insert(QStringLiteral("context"), context_text);
  body.insert(QStringLiteral("mode"), mode);
  if (!tool_name.isEmpty() && !tool_schema_json.isEmpty()) {
    body.insert(QStringLiteral("toolName"), tool_name);
    body.insert(QStringLiteral("toolSchemaJson"), tool_schema_json);
  }

  const QUrl url(ai_backend_base_url_ + QStringLiteral("/api/v1/ai/chat"));
  const auto auth_header = ai_backend_access_token_.isEmpty()
                               ? QString()
                               : QStringLiteral("Bearer ") + ai_backend_access_token_;
  CallProviderAndRelay(request_id, url, QJsonDocument(body).toJson(QJsonDocument::Compact),
                       auth_header, tool_name);
}

void QEditorBridge::StartLocalKeyAiRequest(const QString& request_id, const QString& prompt,
                                           const QString& context_text, const QString& mode,
                                           const QString& tool_name,
                                           const QString& tool_schema_json) {
  // The keychain read is asynchronous; wire a one-shot connection so we call
  // the provider once the key (or its absence) is known.
  auto* key_store = ai_api_key_store_;
  auto loaded_connection = std::make_shared<QMetaObject::Connection>();
  auto missing_connection = std::make_shared<QMetaObject::Connection>();

  *loaded_connection = connect(
      key_store, &auth::AiApiKeyStore::apiKeyLoaded, this,
      [this, request_id, prompt, context_text, mode, tool_name, tool_schema_json, loaded_connection,
       missing_connection](const QString& api_key) {
        QObject::disconnect(*loaded_connection);
        QObject::disconnect(*missing_connection);

        const auto chat_completions_url = ai::ChatCompletionsUrl(ai_local_base_url_);
        if (chat_completions_url.isEmpty()) {
          emit aiRequestFailed(
              request_id,
              QStringLiteral("Invalid AI provider URL \"%1\". Configure an OpenAI-compatible "
                             "URL in Settings > AI.")
                  .arg(ai_local_base_url_));
          return;
        }

        QJsonObject body;
        body.insert(QStringLiteral("model"), ai_local_model_.trimmed().isEmpty()
                                                 ? ToQString(constants::kAiDefaultModel)
                                                 : ai_local_model_.trimmed());
        QJsonArray messages;
        QJsonObject message;
        message.insert(QStringLiteral("role"), QStringLiteral("user"));
        message.insert(QStringLiteral("content"), mode + QStringLiteral(": ") + context_text +
                                                      QStringLiteral("\n\n") + prompt);
        messages.append(message);
        body.insert(QStringLiteral("messages"), messages);

        if (!tool_name.isEmpty() && !tool_schema_json.isEmpty()) {
          // Build an OpenAI-compatible tool-calling request instead of a
          // plain completion: the provider must reply with structured
          // arguments matching `tool_schema_json` rather than prose (see
          // issue #65 — xl-ai ignores plain text responses entirely).
          QJsonParseError schema_parse_error{};
          const auto schema_document =
              QJsonDocument::fromJson(tool_schema_json.toUtf8(), &schema_parse_error);

          QJsonObject function_def;
          function_def.insert(QStringLiteral("name"), tool_name);
          function_def.insert(QStringLiteral("parameters"),
                              schema_parse_error.error == QJsonParseError::NoError
                                  ? schema_document.object()
                                  : QJsonObject{});

          QJsonObject tool_def;
          tool_def.insert(QStringLiteral("type"), QStringLiteral("function"));
          tool_def.insert(QStringLiteral("function"), function_def);
          body.insert(QStringLiteral("tools"), QJsonArray{tool_def});

          QJsonObject tool_choice_function;
          tool_choice_function.insert(QStringLiteral("name"), tool_name);
          QJsonObject tool_choice;
          tool_choice.insert(QStringLiteral("type"), QStringLiteral("function"));
          tool_choice.insert(QStringLiteral("function"), tool_choice_function);
          body.insert(QStringLiteral("tool_choice"), tool_choice);
        }

        CallProviderAndRelay(request_id, QUrl(chat_completions_url),
                             QJsonDocument(body).toJson(QJsonDocument::Compact),
                             QStringLiteral("Bearer ") + api_key, tool_name);
      });

  *missing_connection =
      connect(key_store, &auth::AiApiKeyStore::apiKeyMissing, this,
              [this, request_id, loaded_connection, missing_connection]() {
                QObject::disconnect(*loaded_connection);
                QObject::disconnect(*missing_connection);
                emit aiRequestFailed(request_id,
                                     QStringLiteral("No local AI provider API key is configured."));
              });

  key_store->Load();
}

void QEditorBridge::CallProviderAndRelay(const QString& request_id, const QUrl& url,
                                         const QByteArray& body, const QString& auth_header_value,
                                         const QString& tool_name) {
  if (network_manager_ == nullptr) {
    network_manager_ = new QNetworkAccessManager(this);
  }

  QNetworkRequest request(url);
  request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
  if (!auth_header_value.isEmpty()) {
    request.setRawHeader("Authorization", auth_header_value.toUtf8());
  }

  auto* reply = network_manager_->post(request, body);
  connect(reply, &QNetworkReply::finished, this, [this, request_id, reply, tool_name]() {
    reply->deleteLater();

    if (reply->error() != QNetworkReply::NoError) {
      emit aiRequestFailed(request_id, reply->errorString());
      return;
    }

    const auto raw = reply->readAll();
    QJsonParseError parse_error{};
    const auto document = QJsonDocument::fromJson(raw, &parse_error);
    if (parse_error.error != QJsonParseError::NoError || !document.isObject()) {
      emit aiRequestFailed(request_id, QStringLiteral("AI provider returned an invalid response."));
      return;
    }

    const auto object = document.object();

    if (!tool_name.isEmpty()) {
      // Structured tool-call path: extract the tool call's arguments (a
      // JSON string) instead of prose text.
      QString arguments_json;
      if (object.contains(QStringLiteral("result")) &&
          object.value(QStringLiteral("result")).isObject()) {
        // cppwiki_server envelope: { ok, result: { toolArgumentsJson } }.
        arguments_json = object.value(QStringLiteral("result"))
                             .toObject()
                             .value(QStringLiteral("toolArgumentsJson"))
                             .toString();
      } else if (object.contains(QStringLiteral("choices"))) {
        // Raw OpenAI-compatible tool-calling response (local-key path).
        const auto choices = object.value(QStringLiteral("choices")).toArray();
        if (!choices.isEmpty()) {
          const auto tool_calls = choices.first()
                                      .toObject()
                                      .value(QStringLiteral("message"))
                                      .toObject()
                                      .value(QStringLiteral("tool_calls"))
                                      .toArray();
          if (!tool_calls.isEmpty()) {
            arguments_json = tool_calls.first()
                                 .toObject()
                                 .value(QStringLiteral("function"))
                                 .toObject()
                                 .value(QStringLiteral("arguments"))
                                 .toString();
          }
        }
      }

      if (arguments_json.isEmpty()) {
        emit aiRequestFailed(request_id,
                             QStringLiteral("AI provider returned an empty tool call."));
        return;
      }

      emit aiToolCallReceived(request_id, tool_name, arguments_json);
      emit aiRequestCompleted(request_id);
      return;
    }

    QString text;
    if (object.contains(QStringLiteral("result")) &&
        object.value(QStringLiteral("result")).isObject()) {
      // cppwiki_server envelope: { ok, result: { text } }.
      text = object.value(QStringLiteral("result"))
                 .toObject()
                 .value(QStringLiteral("text"))
                 .toString();
    } else if (object.contains(QStringLiteral("choices"))) {
      // Raw OpenAI-compatible chat completion response (local-key path).
      const auto choices = object.value(QStringLiteral("choices")).toArray();
      if (!choices.isEmpty()) {
        const auto content = choices.first()
                                 .toObject()
                                 .value(QStringLiteral("message"))
                                 .toObject()
                                 .value(QStringLiteral("content"));
        if (content.isString()) {
          text = content.toString();
        } else if (content.isArray()) {
          // Some OpenAI-compatible backends (notably vision-capable models)
          // reply with a content-parts array, e.g.
          // [{"type": "text", "text": "..."}], even for text-only replies,
          // instead of a plain string. Concatenate every part's "text" field.
          for (const auto& part : content.toArray()) {
            const auto part_text = part.toObject().value(QStringLiteral("text"));
            if (part_text.isString()) {
              text += part_text.toString();
            }
          }
        }
      }
    }

    if (text.isEmpty()) {
      emit aiRequestFailed(request_id, QStringLiteral("AI provider returned an empty response."));
      return;
    }

    EmitChunkedCompletion(request_id, text);
  });
}

void QEditorBridge::EmitChunkedCompletion(const QString& request_id, const QString& full_text) {
  // Relays the (already-complete) response as a sequence of bridge signals,
  // since chunk-by-chunk delivery is required by the bridge signal contract
  // (ADR-012) even when the upstream call itself was not a native stream.
  constexpr int kChunkSize = 24;
  for (int offset = 0; offset < full_text.size(); offset += kChunkSize) {
    emit aiChunkReceived(request_id, full_text.mid(offset, kChunkSize));
  }
  emit aiRequestCompleted(request_id);
}

}  // namespace cppwiki::bridge
