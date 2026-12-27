#ifndef CPPWIKI_SRC_GUI_PAGE_H_
#define CPPWIKI_SRC_GUI_PAGE_H_

#include <QWidget>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "app/app_context.h"
#include "backend/backend_client.h"
#include "document/document.h"
#include "gui/i_page.h"

class QWebChannel;
class QWebEngineView;
class QTreeView;
class QPushButton;
class QLabel;
class QVBoxLayout;
class QModelIndex;
class QTimer;
class QWidget;

namespace cppwiki::bridge {
class QEditorBridge;
}

namespace cppwiki::gui {
class DocumentEditorHost;
class DocumentTreeModel;
class DocumentTreeView;
}  // namespace cppwiki::gui

namespace cppwiki {

class Page final : public QWidget, public IPage {
  Q_OBJECT

 public:
  explicit Page(const AppContext& context, QWidget* parent = nullptr);

  Page(const Page&) = delete;
  auto operator=(const Page&) -> Page& = delete;

  ~Page() override;

  [[nodiscard]] auto Title() const -> QString override;
  auto Widget() -> QWidget* override;
  [[nodiscard]] auto SidebarWidget() const -> QWidget*;
  [[nodiscard]] auto ContentWidget() const -> QWidget*;
  // The sidebar's title and Settings/Trash/auth footer stay visible in every rail mode (they are
  // shared shell chrome), while the Documents tree is only shown while Documents mode is active.
  void SetDocumentTreeVisible(bool visible);
  // Re-applies the settings that affect the embedded editor bridge immediately after the
  // Settings dialog is accepted (AI feature flags, local provider and backend AI routing).
  void ApplySettings();
  void ToggleEditMode();
  void SetEditModeEnabled(bool enabled);

  // Re-evaluates the sync-conflict state for the currently open document and
  // re-applies it to the editability gate / tree indicators. Called after a
  // conflict is resolved elsewhere (e.g. from the auto-popup conflict window).
  void RefreshCurrentDocumentConflictState();

  // Native Export entry point (issue #96) for MainWindow's top-level File menu — replaces the
  // removed in-page FileActionsToolbar (NotebookView.tsx) and inline Excalidraw export button.
  // Calls QEditorBridge's existing exportTextToFile() (QFileDialog-backed) directly instead of
  // routing through the JS/React layer. No-ops when no document is open or the open document's
  // kind has no file form, as the wiki page has not.
  void ExportCurrentDocumentToFile();
  // Exports the web-rendered document currently shown in editor_view_ to a PDF chosen via a
  // native save dialog, using QtWebEngine's printToPdf (print media CSS in the editor bundle
  // strips the dark app theme and UI chrome). Not applicable to the native project-board widget.
  void ExportCurrentDocumentToPdf();
  // Native Import entry point (issue #102 follow-up): unlike ExportCurrentDocumentToFile(),
  // deliberately does NOT touch the currently open document — it always creates a brand new
  // document instead, so it no longer depends on a document being open or editable (the old
  // ImportCurrentDocumentFromFile() overwrote the open document and required it to be
  // editable). Picks a source file (.ipynb/.excalidraw/.md), a destination in the tree via
  // ImportDestinationDialog, then creates the new document there.
  void ImportDocumentAsNewFile();

  // Issue #164: exports the currently active workspace (documents + conflicts + workspace root
  // record) to a single portable JSON file picked via QFileDialog. Local-only -- doesn't touch
  // the backend/sync, so it works with no backend configured.
  void BackupCurrentWorkspace();
  // Issue #164: imports a workspace archive produced by BackupCurrentWorkspace() from a file
  // picked via QFileDialog, then refreshes the tree/list to show the restored documents.
  void RestoreWorkspaceFromBackup();

  // Opens the JS-side PropertiesDrawer for the currently selected document, triggered by
  // PropertiesStripWidget's native "Properties" button (see gui/properties_strip_widget.cc) --
  // that widget lives in MainWindow's chrome, not this web page, so it can't call into React
  // directly. No-op when no document is selected or the bridge isn't ready.
  void OpenPropertiesDrawer();

 signals:
  void settingsRequested();
  // The shared document sidebar is visible in every rail mode. Selecting a tree item while
  // another mode is active must bring the Documents page (the selected document) forward.
  void documentsModeRequested();
  void documentStatusChanged(const QString& message, bool is_error);
  void collaborationStatusChanged(const QString& summary, const QString& details, bool is_warning);
  void editModeStateChanged(const QString& label, bool checked, bool enabled);
  // Emitted when the document just opened/loaded has an unresolved sync
  // conflict (ADR-013) — MainWindow uses this to auto-open the standalone
  // conflict resolution window.
  void documentConflictDetected(const QString& page_id, const QString& conflict_id);
  // Emitted whenever the currently open document (or lack thereof) changes in a way that
  // affects the native Import/Export controls (issue #96): on open/close/reload and on
  // editability changes (lock gained/lost, sync conflict). `has_document` is false when no
  // document is selected at all; `kind` is only meaningful when `has_document` is true.
  // MainWindow uses this to show/hide and label its native Import/Export buttons — kinds without
  // a file form, the wiki page among them, have no import/export concept, so it hides them.
  void documentKindStateChanged(document::DocumentKind kind, bool has_document, bool editable);
  // Emitted alongside documentKindStateChanged, carrying the identity PropertiesStripWidget
  // needs to query the knowledge repository directly (it doesn't go through the bridge/JS at
  // all -- see gui/properties_strip_widget.cc). `has_document` false means no document is
  // selected, in which case workspace_id/page_id aren't meaningful.
  void documentPropertiesContextChanged(const QString& workspace_id, const QString& page_id,
                                        bool has_document);
  // Relayed from QEditorBridge::propertiesChanged (see bridge/editor_bridge.h) so
  // PropertiesStripWidget can refresh after an edit made in the JS-side drawer, without needing
  // a direct reference to the bridge object itself.
  void propertiesChanged();

 private:
  void BuildUi();
  void LoadEditor();
  void InstallWebChannelScript();
  // Rejects/cancels native browser file-picker and download requests the embedded editor bundle
  // (Excalidraw) may trigger, which otherwise crash the app in this embedding (issue #82) — see
  // the doc comment at the definition.
  void InstallNativeFilePickerGuards();
  void PopulatePageList();
  void RebuildWorkspaceTree();
  void CreateNewDocument(const QString& workspace_id,
                         document::DocumentKind kind = document::DocumentKind::kWikiPage);
  void CreateChildDocument(const QModelIndex& parent_index,
                           document::DocumentKind kind = document::DocumentKind::kWikiPage);
  void RenameDocument(const QModelIndex& index);
  void DeleteDocument(const QModelIndex& index);
  // Issue #165: opens the modal TrashDialog and refreshes the tree afterward, since restoring a
  // page from it must bring the page back into the visible tree.
  void ShowTrashDialog();
  // Issue #166: opens the modal RevisionHistoryDialog for the document at `index`.
  void ShowRevisionHistoryDialog(const QModelIndex& index);
  void OpenDocumentWithAccess(const QString& page_id);
  void EnterEditMode();
  void ExitEditMode(bool due_to_inactivity = false);
  void ApplyDocumentAccessState(const backend::DocumentAccessState& access_state);
  void UpdateEditModeControls();
  void StartEditInactivityTimer();
  void StopEditInactivityTimer();
  void NoteEditActivity();
  void HandleEditInactivityTimeout();
  void MoveDocument(const QModelIndex& index, int delta);
  void MoveDocumentToPlacement(const QString& source_document_id, const QString& target_parent_id,
                               bool has_parent_id, int target_sort_order,
                               const QString& workspace_id);
  void HandleCreatedDocument(const QVariantMap& response, const QString& workspace_id);
  void SelectDocumentById(const QString& page_id);
  void ExpandWorkspace(const QString& workspace_id);
  void OnTreePressed(const QModelIndex& index);
  void ShowContextMenu(const QPoint& position);
  void HandleDocumentSaved(const QString& page_id, bool success, const QString& message);
  [[nodiscard]] std::set<std::string> CaptureExpandedDocumentIds() const;
  void RestoreExpandedDocumentIds(const std::set<std::string>& expanded_ids);
  void ExpandAncestors(const QString& page_id);
  [[nodiscard]] std::vector<storage::DocumentSummary> FetchAllDocumentSummaries() const;
  [[nodiscard]] std::vector<storage::DocumentSummary> FetchDocumentSummaries(
      const QString& workspace_id) const;
  [[nodiscard]] std::optional<std::string> MapToParentDocumentId(const QModelIndex& index) const;
  [[nodiscard]] std::optional<QString> WorkspaceIdFromIndex(const QModelIndex& index) const;
  void ActivateWorkspace(const QString& workspace_id);

  bool ApplyBridgeSessionContext();
  void RefreshSelectedDocumentAccess();
  void UpdateAuthCard();
  void RefreshPageListIfChanged();
  void RefreshWorkspaceHydrationState();
  void ApplyConflictStateForDocument(const QString& page_id);
  void RefreshConflictedDocumentIndicators();
  // Emits documentKindStateChanged() with the current selection/kind/editability. Called
  // wherever those change (document load/load-failure/selection-cleared, and from
  // UpdateEditModeControls() so editability-only changes are also reflected).
  void EmitDocumentKindState();
  void ExportPersistedCurrentDocument();
  // Puts the editor of the currently open document on screen: the web editor, or the native
  // editor of its kind when the kind has one (issue #113/#127, the project board). Called from
  // the documentLoaded/documentLoadFailed/documentSelectionCleared handlers, right after
  // current_document_kind_ is updated.
  void ShowEditorForCurrentDocument();
  // The user edited the open document in the native editor of `kind`; persists its snapshot.
  void HandleNativeDocumentEdited(document::DocumentKind kind);

  const AppContext& context_;
  QWidget* page_panel_ = nullptr;
  QWidget* sidebar_tree_container_ = nullptr;
  gui::DocumentTreeView* workspace_tree_view_ = nullptr;
  std::unique_ptr<gui::DocumentTreeModel> workspace_tree_model_;
  QWidget* content_widget_ = nullptr;
  gui::DocumentEditorHost* editor_host_ = nullptr;
  QPushButton* settings_button_ = nullptr;
  QPushButton* trash_button_ = nullptr;
  QLabel* profile_avatar_label_ = nullptr;
  QLabel* profile_name_label_ = nullptr;
  QLabel* profile_hint_label_ = nullptr;
  QPushButton* profile_action_button_ = nullptr;
  QWebEngineView* editor_view_ = nullptr;
  QWebChannel* channel_ = nullptr;
  bridge::QEditorBridge* editor_bridge_ = nullptr;
  QString selected_page_id_;
  QString current_workspace_id_{QStringLiteral("default")};
  // URL of an image explicitly selected through the native context menu. Only this download is
  // allowed through the embedded browser; unrelated browser downloads remain blocked.
  QString pending_image_download_url_;
  QStringList available_workspace_ids_{QStringList{QStringLiteral("default")}};
  bool current_document_editable_ = false;
  bool current_document_local_only_ = true;
  // Kind of the currently open document (ADR-017), mirrored from the "kind" field of the
  // documentLoaded payload — see EmitDocumentKindState(). Meaningless while selected_page_id_ is
  // empty (no document open); defaults to kWikiPage, matching PageMetadata's default.
  document::DocumentKind current_document_kind_ = document::DocumentKind::kWikiPage;
  bool export_after_save_ = false;
  bool pending_inactivity_exit_notice_ = false;
  QTimer* edit_inactivity_timer_ = nullptr;
  std::vector<storage::DocumentSummary> last_document_summaries_;
};

}  // namespace cppwiki

#endif  // CPPWIKI_SRC_GUI_PAGE_H_
