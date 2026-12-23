#include "storage/document_access.h"

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <QUuid>
#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "document/document_kind_registry.h"
#include "document/document_plain_text.h"
#include "document/document_validator.h"
#include "knowledge/knowledge_record.h"
#include "storage/local_document_repository.h"

namespace cppwiki::storage {
namespace {

auto ToByteArray(std::string_view text) -> QByteArray {
  return QByteArray(text.data(), static_cast<qsizetype>(text.size()));
}

auto LiveKindMatches(const document::DocumentKind& kind, std::string_view expected) -> bool {
  return kind.key() == expected;
}

auto NewId() -> std::string {
  return QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
}

// Writes the connector-supplied property values using the target kind's property catalog. A
// definition is reused across pages (and kinds) only when name, value kind and options match,
// mirroring MeetingRecorder's property seeding. Returns false when a property is not declared by
// the kind or the repository rejects a definition/value.
auto SaveConnectorProperties(const std::shared_ptr<LocalDocumentRepository>& repository,
                             const document::DocumentKindDescriptor& descriptor,
                             const plugins::DocumentWrite& write, const std::string& now) -> bool {
  if (write.properties.empty()) {
    return true;
  }
  for (const auto& [name, value] : write.properties) {
    (void)value;
    const auto declared = std::find_if(
        descriptor.property_catalog.begin(), descriptor.property_catalog.end(),
        [&name](const document::DocumentKindPropertySpec& spec) { return spec.name == name; });
    if (declared == descriptor.property_catalog.end()) {
      return false;
    }
  }

  auto definitions_result = repository->ListPropertyDefinitions(write.workspace_id);
  if (definitions_result.error.has_value()) {
    return false;
  }
  auto definitions = std::move(definitions_result.definitions);
  auto values_result = repository->ListPagePropertyValues(write.workspace_id, write.id);
  if (values_result.error.has_value()) {
    return false;
  }
  std::map<std::string, knowledge::PagePropertyValue> existing_values;
  for (const auto& value : values_result.values) {
    existing_values.emplace(value.property_definition_id, value);
  }
  const auto author = write.updated_by.empty() ? std::string("connector") : write.updated_by;

  for (const auto& spec : descriptor.property_catalog) {
    const auto property = write.properties.find(spec.name);
    if (property == write.properties.end()) {
      continue;
    }
    auto definition_it = std::find_if(definitions.begin(), definitions.end(),
                                      [&spec](const knowledge::PropertyDefinition& value) {
                                        return value.state == knowledge::RecordState::kActive &&
                                               value.name == spec.name &&
                                               value.value_kind == spec.value_kind &&
                                               value.options == spec.options;
                                      });
    knowledge::PropertyDefinition definition;
    if (definition_it != definitions.end()) {
      definition = *definition_it;
    } else {
      definition.id = NewId();
      definition.workspace_id = write.workspace_id;
      definition.name = spec.name;
      definition.value_kind = spec.value_kind;
      definition.options = spec.options;
      definition.audit = knowledge::AuditMetadata{
          .created_at = now, .updated_at = now, .created_by = author, .updated_by = author};
      if (repository->SavePropertyDefinition(definition).error.has_value()) {
        return false;
      }
      definitions.push_back(definition);
    }

    std::vector<std::string> wanted;
    if (!property->second.empty()) {
      wanted.push_back(property->second);
    }
    if (wanted.empty()) {
      continue;
    }
    const auto existing = existing_values.find(definition.id);
    if (existing != existing_values.end()) {
      if (existing->second.values == wanted) {
        continue;
      }
      auto value = existing->second;
      value.values = wanted;
      value.audit.updated_at = now;
      value.audit.updated_by = author;
      if (repository->SavePagePropertyValue(value).error.has_value()) {
        return false;
      }
      continue;
    }
    knowledge::PagePropertyValue value;
    value.id = NewId();
    value.workspace_id = write.workspace_id;
    value.page_id = write.id;
    value.property_definition_id = definition.id;
    value.values = wanted;
    value.audit = knowledge::AuditMetadata{
        .created_at = now, .updated_at = now, .created_by = author, .updated_by = author};
    if (repository->SavePagePropertyValue(value).error.has_value()) {
      return false;
    }
  }
  return true;
}

}  // namespace

RepositoryDocumentAccess::RepositoryDocumentAccess(
    std::shared_ptr<LocalDocumentRepository> repository)
    : repository_(std::move(repository)) {}

void RepositoryDocumentAccess::SetRepository(std::shared_ptr<LocalDocumentRepository> repository) {
  std::lock_guard lock(mutex_);
  repository_ = std::move(repository);
}

auto RepositoryDocumentAccess::CurrentRepository() const
    -> std::shared_ptr<LocalDocumentRepository> {
  std::lock_guard lock(mutex_);
  return repository_;
}

auto RepositoryDocumentAccess::Read(std::string_view kind, std::string_view id)
    -> std::optional<std::string> {
  const auto repository = CurrentRepository();
  if (!repository) {
    return std::nullopt;
  }
  const auto loaded = repository->LoadDocument(id);
  if (!loaded.document.has_value() || !LiveKindMatches(loaded.document->metadata.kind, kind)) {
    return std::nullopt;
  }
  return loaded.document->raw_snapshot_json;
}

auto RepositoryDocumentAccess::Write(std::string_view kind, std::string_view id,
                                     std::string_view body) -> bool {
  const auto repository = CurrentRepository();
  if (!repository) {
    return false;
  }
  auto loaded = repository->LoadDocument(id);
  if (!loaded.document.has_value() || !LiveKindMatches(loaded.document->metadata.kind, kind)) {
    return false;
  }
  const auto& registry = document::DocumentKindRegistry::Default();
  if (registry.Find(kind) == nullptr) {
    return false;
  }
  const auto validation = document::DocumentValidator::ParseAndValidateSnapshot(
      ToByteArray(body), registry.FromKey(kind));
  if (validation.error.has_value()) {
    return false;
  }
  auto record = std::move(*loaded.document);
  record.raw_snapshot_json =
      validation.raw_snapshot_json.empty() ? std::string(body) : validation.raw_snapshot_json;
  if (validation.snapshot.has_value()) {
    record.snapshot = *validation.snapshot;
  }
  record.metadata.content_version += 1;
  record.metadata.updated_at =
      QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
  return !repository->SaveDocument(record).error.has_value();
}

auto RepositoryDocumentAccess::Save(const plugins::DocumentWrite& write) -> bool {
  const auto repository = CurrentRepository();
  if (!repository) {
    return false;
  }
  if (write.id.empty() || write.kind.empty() || write.title.empty() || write.workspace_id.empty()) {
    return false;
  }
  const auto& registry = document::DocumentKindRegistry::Default();
  if (registry.Find(write.kind) == nullptr) {
    return false;
  }
  const auto validation = document::DocumentValidator::ParseAndValidateSnapshot(
      ToByteArray(write.body), registry.FromKey(write.kind));
  if (validation.error.has_value()) {
    return false;
  }
  const auto now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
  auto loaded = repository->LoadDocument(write.id);
  DocumentRecord record;
  if (loaded.document.has_value()) {
    if (!LiveKindMatches(loaded.document->metadata.kind, write.kind)) {
      return false;
    }
    if (write.expected_content_version.has_value() &&
        loaded.document->metadata.content_version != *write.expected_content_version) {
      return false;
    }
    record = std::move(*loaded.document);
    record.metadata.title = write.title;
    record.metadata.workspace_id = write.workspace_id;
    if (write.parent_id.has_value()) {
      record.metadata.parent_id = write.parent_id;
    }
    record.metadata.updated_at = now;
    if (!write.updated_by.empty()) {
      record.metadata.updated_by = write.updated_by;
    }
    record.metadata.content_version += 1;
    record.metadata.trashed_at = std::nullopt;
    record.raw_snapshot_json = validation.raw_snapshot_json.empty() ? std::string(write.body)
                                                                    : validation.raw_snapshot_json;
    if (validation.snapshot.has_value()) {
      record.snapshot = *validation.snapshot;
    }
  } else {
    if (write.expected_content_version.has_value()) {
      return false;
    }
    record.metadata.id = write.id;
    record.metadata.schema_version = document::SchemaVersion::kV1;
    record.metadata.kind = registry.FromKey(write.kind);
    record.metadata.title = write.title;
    record.metadata.workspace_id = write.workspace_id;
    record.metadata.parent_id = write.parent_id;
    record.metadata.created_at = now;
    record.metadata.updated_at = now;
    record.metadata.created_by = write.updated_by.empty() ? "connector" : write.updated_by;
    record.metadata.updated_by = record.metadata.created_by;
    record.metadata.content_version = 1;
    record.raw_snapshot_json = validation.raw_snapshot_json.empty() ? std::string(write.body)
                                                                    : validation.raw_snapshot_json;
    if (validation.snapshot.has_value()) {
      record.snapshot = *validation.snapshot;
    }
  }
  const auto descriptor = registry.Find(write.kind);
  if (descriptor == nullptr) {
    return false;
  }
  // Validate declared property names before saving the body; a rejected property must not leave a
  // document whose provenance is only partially written. The property values themselves are
  // saved after the document so they can point at an existing page id.
  for (const auto& [name, value] : write.properties) {
    (void)value;
    const auto declared = std::find_if(
        descriptor->property_catalog.begin(), descriptor->property_catalog.end(),
        [&name](const document::DocumentKindPropertySpec& spec) { return spec.name == name; });
    if (declared == descriptor->property_catalog.end()) {
      return false;
    }
  }
  if (repository->SaveDocument(record).error.has_value()) {
    return false;
  }
  return SaveConnectorProperties(repository, *descriptor, write, now);
}

auto RepositoryDocumentAccess::Trash(std::string_view kind, std::string_view id) -> bool {
  const auto repository = CurrentRepository();
  if (!repository) {
    return false;
  }
  auto loaded = repository->LoadDocument(id);
  if (!loaded.document.has_value() || !LiveKindMatches(loaded.document->metadata.kind, kind)) {
    return false;
  }
  if (loaded.document->metadata.trashed_at.has_value()) {
    return true;
  }
  loaded.document->metadata.trashed_at =
      QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
  loaded.document->metadata.updated_at = *loaded.document->metadata.trashed_at;
  loaded.document->metadata.content_version += 1;
  return !repository->SaveDocument(*loaded.document).error.has_value();
}

auto RepositoryDocumentAccess::List(std::string_view kind) -> std::vector<std::string> {
  const auto repository = CurrentRepository();
  if (!repository) {
    return {};
  }
  const auto listing = repository->ListDocuments();
  if (listing.error.has_value()) {
    return {};
  }
  std::vector<std::string> ids;
  for (const auto& summary : listing.documents) {
    if (!LiveKindMatches(summary.kind, kind) || summary.trashed_at.has_value()) {
      continue;
    }
    ids.push_back(summary.id);
  }
  return ids;
}

auto RepositoryDocumentAccess::ListDocuments() -> std::vector<plugins::DocumentAccessEntry> {
  const auto repository = CurrentRepository();
  if (!repository) {
    return {};
  }
  const auto listing = repository->ListDocuments();
  if (listing.error.has_value()) {
    return {};
  }
  const auto& registry = document::DocumentKindRegistry::Default();
  std::vector<plugins::DocumentAccessEntry> entries;
  entries.reserve(listing.documents.size());
  for (const auto& summary : listing.documents) {
    if (summary.trashed_at.has_value()) {
      continue;
    }
    std::string body_text;
    if (const auto loaded = repository->LoadDocument(summary.id); loaded.document.has_value()) {
      const auto raw = ToByteArray(loaded.document->raw_snapshot_json);
      if (const auto* descriptor = registry.Find(summary.kind);
          descriptor != nullptr && descriptor->plain_text) {
        body_text = descriptor->plain_text(raw);
      } else {
        body_text = document::JsonPlainTextFromSnapshot(raw);
      }
    }
    plugins::DocumentAccessEntry entry;
    entry.id = summary.id;
    entry.kind = std::string(summary.kind.key());
    entry.title = summary.title;
    entry.workspace_id = summary.workspace_id;
    entry.content_version = summary.content_version;
    entry.updated_at = summary.updated_at;
    entry.text = summary.title;
    if (!body_text.empty()) {
      entry.text += '\n';
      entry.text += body_text;
    }
    entries.push_back(std::move(entry));
  }
  return entries;
}

}  // namespace cppwiki::storage
