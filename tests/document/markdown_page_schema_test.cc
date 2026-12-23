#include "document/markdown_page_schema.h"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

#include "document/document_kind_registry.h"
#include "document/document_validator.h"

namespace {

namespace document = cppwiki::document;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto MakeDocument() -> document::MarkdownPageDocument {
  document::MarkdownPageDocument page;
  page.title = "Sales playbook";
  page.markdown = "# Sales\n\nUse the **enterprise** motion.";
  page.source.system = "outline";
  page.source.base_url = "https://saleswiki.raftds.com";
  page.source.collection_id = "collection-1";
  page.source.collection_name = "Playbooks";
  page.source.document_id = "doc-1";
  page.source.url = "https://saleswiki.raftds.com/doc-1";
  page.source.revision = "42";
  page.source.updated_at = "2026-12-18T10:00:00.000Z";
  return page;
}

void TestRoundTripAndPlainText() {
  const auto page = MakeDocument();
  const auto json = document::SerializeMarkdownPageDocument(page);
  const auto validation = document::ValidateMarkdownPageSnapshotJson(json);
  Require(!validation.error, "a valid markdown page snapshot should validate");
  document::MarkdownPageDocument parsed;
  std::string error;
  Require(document::ParseMarkdownPageDocument(
              std::string_view(json.constData(), static_cast<std::size_t>(json.size())), &parsed,
              &error),
          "the markdown page should parse: " + error);
  Require(parsed.title == page.title && parsed.markdown == page.markdown,
          "title and markdown should round-trip");
  Require(parsed.source.system == "outline" && parsed.source.collection_id == "collection-1" &&
              parsed.source.document_id == "doc-1" && parsed.source.revision == "42",
          "source provenance should round-trip");
  Require(document::MarkdownPagePlainTextFromSnapshot(json).find("enterprise") != std::string::npos,
          "the plain-text extractor should expose the markdown body");
}

void TestTemplateAndMalformedPayloads() {
  const auto empty = document::MakeEmptyMarkdownPageSnapshot("doc-empty", "Empty imported page");
  const auto validation = document::ValidateMarkdownPageSnapshotJson(empty);
  Require(!validation.error, "the empty markdown page template should validate");
  document::MarkdownPageDocument parsed;
  Require(document::ParseMarkdownPageDocument(
              std::string_view(empty.constData(), static_cast<std::size_t>(empty.size())), &parsed,
              nullptr),
          "the empty markdown page template should parse");
  Require(parsed.title == "Empty imported page" && parsed.markdown.empty(),
          "the template should carry the supplied title and an empty body");

  Require(document::ValidateMarkdownPageSnapshotJson("{not json").error.has_value(),
          "invalid JSON should be rejected");
  Require(document::ValidateMarkdownPageSnapshotJson("[]").error.has_value(),
          "a non-object root should be rejected");
  auto object =
      QJsonDocument::fromJson(document::SerializeMarkdownPageDocument(MakeDocument())).object();
  object.insert(QStringLiteral("schema_version"), 2);
  Require(document::ValidateMarkdownPageSnapshotJson(
              QJsonDocument(object).toJson(QJsonDocument::Compact))
              .error.has_value(),
          "an unknown schema version should be rejected");
  object =
      QJsonDocument::fromJson(document::SerializeMarkdownPageDocument(MakeDocument())).object();
  object.insert(QStringLiteral("markdown"), 7);
  Require(document::ValidateMarkdownPageSnapshotJson(
              QJsonDocument(object).toJson(QJsonDocument::Compact))
              .error.has_value(),
          "a non-string markdown field should be rejected");
  object =
      QJsonDocument::fromJson(document::SerializeMarkdownPageDocument(MakeDocument())).object();
  auto source = object.value(QStringLiteral("source")).toObject();
  source.insert(QStringLiteral("revision"), 42);
  object.insert(QStringLiteral("source"), source);
  const auto source_validation = document::ValidateMarkdownPageSnapshotJson(
      QJsonDocument(object).toJson(QJsonDocument::Compact));
  Require(source_validation.error.has_value() &&
              source_validation.error->code == document::ValidationErrorCode::kInvalidMarkdownPage,
          "a non-string source field should be rejected with the markdown-page error code");
}

void TestKindRegistrationAndExtractor() {
  const auto* descriptor =
      document::DocumentKindRegistry::Default().Find(document::DocumentKind::kMarkdownPage);
  Require(descriptor != nullptr && descriptor->plain_text != nullptr,
          "the markdown page kind should be registered with a plain-text extractor");
  const auto page = MakeDocument();
  Require(descriptor->plain_text(document::SerializeMarkdownPageDocument(page)).find("Sales") !=
              std::string::npos,
          "the registered extractor should read the markdown body");
}

}  // namespace

int main() {
  TestRoundTripAndPlainText();
  TestTemplateAndMalformedPayloads();
  TestKindRegistrationAndExtractor();
  std::cout << "markdown page schema tests passed\n";
  return EXIT_SUCCESS;
}
