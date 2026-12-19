#ifndef CPPWIKI_SRC_PLUGINS_LIVE_PROMPTER_PROMPTER_PANEL_H_
#define CPPWIKI_SRC_PLUGINS_LIVE_PROMPTER_PROMPTER_PANEL_H_

#include <QStringList>
#include <QWidget>
#include <functional>
#include <string>
#include <vector>

class QLabel;
class QListWidget;
class QTimer;

namespace cppwiki::plugins {

struct PrompterHint {
  QString text;
  QStringList evidence_ids;

  auto operator==(const PrompterHint& other) const -> bool = default;
};

// Native side-panel view for the live-prompter plugin. The worker thread never touches this
// widget: the panel polls a thread-safe provider at a short interval, so a slow model call cannot
// block or re-enter the GUI thread.
class PrompterPanel final : public QWidget {
 public:
  using Provider = std::function<std::vector<PrompterHint>()>;

  explicit PrompterPanel(Provider provider, QWidget* parent = nullptr);
  PrompterPanel(const PrompterPanel&) = delete;
  auto operator=(const PrompterPanel&) -> PrompterPanel& = delete;
  ~PrompterPanel() override;

  void Refresh();

 private:
  Provider provider_;
  QTimer* timer_ = nullptr;
  QLabel* title_label_ = nullptr;
  QLabel* status_label_ = nullptr;
  QListWidget* hints_list_ = nullptr;
  std::vector<PrompterHint> shown_;
};

}  // namespace cppwiki::plugins

#endif  // CPPWIKI_SRC_PLUGINS_LIVE_PROMPTER_PROMPTER_PANEL_H_
