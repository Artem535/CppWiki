#ifndef CPPWIKI_SRC_GUI_UNIFIED_SEARCH_DIALOG_H_
#define CPPWIKI_SRC_GUI_UNIFIED_SEARCH_DIALOG_H_

#include <QDialog>
#include <functional>
#include <string_view>
#include <vector>

#include "plugins/api/search.h"

class QLabel;
class QLineEdit;
class QTreeWidget;

namespace cppwiki::gui {

// Minimal unified-search entry point: one query box and one result list. The dialog knows
// nothing about any concrete provider; it renders whatever SearchProviderResult blocks the host
// returns, including an explicit no-data/error state and a no-providers state.
class UnifiedSearchDialog final : public QDialog {
 public:
  using SearchFunction =
      std::function<std::vector<plugins::SearchProviderResult>(std::string_view query)>;

  explicit UnifiedSearchDialog(SearchFunction search, QWidget* parent = nullptr);
  UnifiedSearchDialog(const UnifiedSearchDialog&) = delete;
  auto operator=(const UnifiedSearchDialog&) -> UnifiedSearchDialog& = delete;
  ~UnifiedSearchDialog() override;

  void RunSearch();

 private:
  SearchFunction search_;
  QLineEdit* query_edit_ = nullptr;
  QLabel* status_label_ = nullptr;
  QTreeWidget* results_ = nullptr;
};

}  // namespace cppwiki::gui

#endif  // CPPWIKI_SRC_GUI_UNIFIED_SEARCH_DIALOG_H_
