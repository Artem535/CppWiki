#include "gui/markdown/markdown_page_viewer.h"

#include <QApplication>
#include <QByteArray>
#include <QLabel>
#include <QTextBrowser>
#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

#include "document/markdown_page_schema.h"

namespace {

namespace document = cppwiki::document;
namespace gui = cppwiki::gui;

void Require(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << '\n';
    std::exit(EXIT_FAILURE);
  }
}

auto MakePageJson() -> QByteArray {
  document::MarkdownPageDocument page;
  page.title = "Sales playbook";
  page.markdown = "# Playbook\n\nUse the enterprise motion.";
  page.source.system = "outline";
  page.source.base_url = "https://saleswiki.raftds.com";
  page.source.collection_id = "collection-1";
  page.source.collection_name = "Sales";
  page.source.document_id = "doc-1";
  page.source.url = "https://saleswiki.raftds.com/doc-1";
  page.source.revision = "42";
  page.source.updated_at = "2026-12-18T10:00:00.000Z";
  return document::SerializeMarkdownPageDocument(page);
}

void TestViewerRendersMarkdownAndProvenance() {
  const auto json = MakePageJson();
  gui::MarkdownPageViewer viewer;
  viewer.Load(json);
  auto* title = viewer.Widget()->findChild<QLabel*>(QStringLiteral("markdown-page-title"));
  auto* metadata = viewer.Widget()->findChild<QLabel*>(QStringLiteral("markdown-page-metadata"));
  auto* body = viewer.Widget()->findChild<QTextBrowser*>(QStringLiteral("markdown-page-body"));
  Require(title != nullptr && metadata != nullptr && body != nullptr,
          "the markdown viewer should provide its display widgets");
  Require(title->text() == QStringLiteral("Sales playbook"), "the page title should be displayed");
  Require(metadata->text().contains(QStringLiteral("Source: outline")) &&
              metadata->text().contains(QStringLiteral("Collection: Sales (collection-1)")) &&
              metadata->text().contains(QStringLiteral("Revision: 42")),
          "the source provenance should be displayed");
  Require(body->toPlainText().contains(QStringLiteral("enterprise motion")),
          "the markdown body should be rendered");
  Require(viewer.Snapshot() == json, "the viewer should preserve the raw snapshot");

  gui::MarkdownPageViewer invalid;
  invalid.Load(QByteArray("[]"));
  auto* invalid_metadata =
      invalid.Widget()->findChild<QLabel*>(QStringLiteral("markdown-page-metadata"));
  Require(invalid_metadata != nullptr &&
              invalid_metadata->text().contains(QStringLiteral("could not be loaded")),
          "an invalid imported page should show a readable error");
}

}  // namespace

int main(int argc, char** argv) {
  qputenv("QT_QPA_PLATFORM", QByteArray("offscreen"));
  QApplication application(argc, argv);
  TestViewerRendersMarkdownAndProvenance();
  std::cout << "markdown page viewer tests passed\n";
  return EXIT_SUCCESS;
}
