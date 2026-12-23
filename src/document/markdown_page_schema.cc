#include "document/markdown_page_schema.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace cppwiki::document {
namespace {

auto ReadString(const QJsonValue& value, std::string* out) -> bool {
  if (!value.isString()) {
    return false;
  }
  *out = value.toString().toStdString();
  return true;
}

auto ReadSourceString(const QJsonObject& source, const char* key, std::string* out,
                      std::string* error) -> bool {
  const auto value = source.value(QString::fromLatin1(key));
  if (value.isUndefined()) {
    return true;
  }
  if (!value.isString()) {
    *error = std::string("markdown page source field '") + key + "' must be a string.";
    return false;
  }
  *out = value.toString().toStdString();
  return true;
}

auto ParseMarkdownPageImpl(std::string_view snapshot_json, std::string* error)
    -> std::optional<MarkdownPageDocument> {
  QJsonParseError parse_error{};
  const auto parsed = QJsonDocument::fromJson(
      QByteArray(snapshot_json.data(), static_cast<qsizetype>(snapshot_json.size())), &parse_error);
  if (parse_error.error != QJsonParseError::NoError || !parsed.isObject()) {
    *error = "A markdown page snapshot must be a JSON object.";
    return std::nullopt;
  }
  const auto root = parsed.object();
  const auto schema_version = root.value(QStringLiteral("schema_version"));
  if (!schema_version.isDouble() || schema_version.toInteger() != 1) {
    *error = "A markdown page snapshot must have schema_version 1.";
    return std::nullopt;
  }
  MarkdownPageDocument document;
  if (!ReadString(root.value(QStringLiteral("title")), &document.title)) {
    *error = "A markdown page snapshot must have a title string.";
    return std::nullopt;
  }
  if (!ReadString(root.value(QStringLiteral("markdown")), &document.markdown)) {
    *error = "A markdown page snapshot must have a markdown string.";
    return std::nullopt;
  }
  const auto source_value = root.value(QStringLiteral("source"));
  if (!source_value.isUndefined()) {
    if (!source_value.isObject()) {
      *error = "A markdown page source must be an object.";
      return std::nullopt;
    }
    const auto source = source_value.toObject();
    if (!ReadSourceString(source, "system", &document.source.system, error) ||
        !ReadSourceString(source, "base_url", &document.source.base_url, error) ||
        !ReadSourceString(source, "collection_id", &document.source.collection_id, error) ||
        !ReadSourceString(source, "collection_name", &document.source.collection_name, error) ||
        !ReadSourceString(source, "document_id", &document.source.document_id, error) ||
        !ReadSourceString(source, "url", &document.source.url, error) ||
        !ReadSourceString(source, "revision", &document.source.revision, error) ||
        !ReadSourceString(source, "updated_at", &document.source.updated_at, error)) {
      return std::nullopt;
    }
  }
  return document;
}

auto JsonString(const std::string& value) -> QJsonValue {
  return QJsonValue(QString::fromStdString(value));
}

}  // namespace

auto SerializeMarkdownPageDocument(const MarkdownPageDocument& document) -> QByteArray {
  QJsonObject source;
  source.insert(QStringLiteral("system"), JsonString(document.source.system));
  source.insert(QStringLiteral("base_url"), JsonString(document.source.base_url));
  source.insert(QStringLiteral("collection_id"), JsonString(document.source.collection_id));
  source.insert(QStringLiteral("collection_name"), JsonString(document.source.collection_name));
  source.insert(QStringLiteral("document_id"), JsonString(document.source.document_id));
  source.insert(QStringLiteral("url"), JsonString(document.source.url));
  source.insert(QStringLiteral("revision"), JsonString(document.source.revision));
  source.insert(QStringLiteral("updated_at"), JsonString(document.source.updated_at));

  QJsonObject root;
  root.insert(QStringLiteral("schema_version"), 1);
  root.insert(QStringLiteral("title"), JsonString(document.title));
  root.insert(QStringLiteral("markdown"), JsonString(document.markdown));
  root.insert(QStringLiteral("source"), source);
  return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

auto ParseMarkdownPageDocument(std::string_view snapshot_json, MarkdownPageDocument* document,
                               std::string* error) -> bool {
  std::string local_error;
  auto parsed = ParseMarkdownPageImpl(snapshot_json, &local_error);
  if (!parsed) {
    if (error != nullptr) {
      *error = local_error;
    }
    return false;
  }
  if (document != nullptr) {
    *document = std::move(*parsed);
  }
  return true;
}

auto ValidateMarkdownPageSnapshotJson(const QByteArray& snapshot_json)
    -> DocumentValidator::Result {
  DocumentValidator::Result result;
  result.raw_snapshot_json =
      std::string(snapshot_json.constData(), static_cast<std::size_t>(snapshot_json.size()));
  std::string error;
  auto parsed = ParseMarkdownPageImpl(
      std::string_view(snapshot_json.constData(), static_cast<std::size_t>(snapshot_json.size())),
      &error);
  if (!parsed) {
    // Keep the general JSON/root error codes where they are useful to callers; the markdown
    // page-specific shape error is reported for the object/content fields.
    QJsonParseError parse_error{};
    const auto document = QJsonDocument::fromJson(snapshot_json, &parse_error);
    ValidationErrorCode code = ValidationErrorCode::kInvalidMarkdownPage;
    if (parse_error.error != QJsonParseError::NoError) {
      code = ValidationErrorCode::kInvalidJson;
    } else if (!document.isObject()) {
      code = ValidationErrorCode::kInvalidRoot;
    }
    result.error = ValidationError{.code = code, .message = std::move(error)};
    return result;
  }
  result.document = std::nullopt;
  return result;
}

auto MakeEmptyMarkdownPageSnapshot(std::string_view document_id, std::string_view title)
    -> QByteArray {
  MarkdownPageDocument document;
  document.title = title.empty() ? std::string("Markdown page") : std::string(title);
  document.source.document_id = std::string(document_id);
  return SerializeMarkdownPageDocument(document);
}

auto MarkdownPagePlainTextFromSnapshot(const QByteArray& snapshot_json) -> std::string {
  MarkdownPageDocument document;
  if (!ParseMarkdownPageDocument(std::string_view(snapshot_json.constData(),
                                                  static_cast<std::size_t>(snapshot_json.size())),
                                 &document, nullptr)) {
    return {};
  }
  return document.markdown;
}

}  // namespace cppwiki::document
