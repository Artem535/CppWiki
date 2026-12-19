#include "storage/document_access.h"

#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "document/document_kind_registry.h"
#include "document/document_plain_text.h"
#include "document/document_validator.h"
#include "storage/local_document_repository.h"

namespace cppwiki::storage {
namespace {

auto ToByteArray(std::string_view text) -> QByteArray {
  return QByteArray(text.data(), static_cast<qsizetype>(text.size()));
}

auto LiveKindMatches(const document::DocumentKind& kind, std::string_view expected) -> bool {
  return kind.key() == expected;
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
