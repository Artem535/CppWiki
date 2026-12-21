#include "gui/matrix_chat_page.h"

#include <Quotient/connection.h>
#include <Quotient/eventitem.h>
#include <Quotient/events/roomevent.h>
#include <Quotient/events/roommessageevent.h>
#include <Quotient/eventstats.h>
#include <Quotient/room.h>
#include <Quotient/roommember.h>
#include <Quotient/settings.h>
#include <qtkeychain/keychain.h>

#include <QAbstractItemView>
#include <QColor>
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFontMetrics>
#include <QFormLayout>
#include <QFrame>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QHashFunctions>
#include <QKeyEvent>
#include <QLabel>
#include <QLayoutItem>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QPainter>
#include <QPalette>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QStringList>
#include <QStyle>
#include <QStyleOptionViewItem>
#include <QStyledItemDelegate>
#include <QTextEdit>
#include <QTimer>
#include <QUuid>
#include <QVBoxLayout>
#include <algorithm>
#include <cstddef>
#include <functional>
#include <limits>
#include <oclero/qlementine/style/QlementineStyle.hpp>
#include <oclero/qlementine/style/Theme.hpp>
#include <utility>
#include <vector>

#include "backend/backend_client.h"

namespace cppwiki::gui {

namespace {

constexpr int kRoomPreviewRole = Qt::UserRole + 1;
constexpr int kRoomTimestampRole = Qt::UserRole + 2;
constexpr int kRoomUnreadRole = Qt::UserRole + 3;
constexpr int kRoomInitialsRole = Qt::UserRole + 4;
constexpr int kRoomColorRole = Qt::UserRole + 5;
constexpr int kRoomTopicRole = Qt::UserRole + 6;

auto AppTheme() -> const oclero::qlementine::Theme& {
  static const oclero::qlementine::Theme fallback;
  if (const auto* style = oclero::qlementine::appStyle()) {
    return style->theme();
  }
  return fallback;
}

auto CssColor(const QColor& color) -> QString {
  return QStringLiteral("rgba(%1, %2, %3, %4)")
      .arg(color.red())
      .arg(color.green())
      .arg(color.blue())
      .arg(color.alpha());
}

auto SecondaryColor(const QColor& color) -> QColor {
  QColor result = color;
  result.setAlpha(160);
  return result;
}

auto AvatarColor(const QString& key) -> QColor {
  const auto hash = static_cast<quint32>(qHash(key));
  return QColor::fromHsv(static_cast<int>(hash % 360u), 120, 185);
}

auto InitialsFor(const QString& name) -> QString {
  QString initials;
  bool atWordStart = true;
  for (const QChar character : name) {
    if (!character.isLetterOrNumber()) {
      atWordStart = true;
      continue;
    }
    if (atWordStart) {
      initials.append(character.toUpper());
      atWordStart = false;
      if (initials.size() >= 2) {
        break;
      }
    }
  }
  if (initials.isEmpty()) {
    initials = QString(name.trimmed().left(1)).toUpper();
  }
  return initials;
}

auto FormatRoomTimestamp(const QDateTime& timestamp) -> QString {
  if (!timestamp.isValid()) {
    return {};
  }
  const QDateTime local = timestamp.toLocalTime();
  const QDate today = QDate::currentDate();
  if (local.date() == today) {
    return local.time().toString(QStringLiteral("HH:mm"));
  }
  if (local.date().year() == today.year()) {
    return local.toString(QStringLiteral("dd.MM"));
  }
  return local.toString(QStringLiteral("dd.MM.yy"));
}

auto FormatMessageTimestamp(const QDateTime& timestamp) -> QString {
  return timestamp.isValid() ? timestamp.toLocalTime().time().toString(QStringLiteral("HH:mm"))
                             : QString();
}

auto FormatDayLabel(const QDate& date) -> QString {
  const QDate today = QDate::currentDate();
  if (date == today) {
    return QStringLiteral("Today");
  }
  if (date == today.addDays(-1)) {
    return QStringLiteral("Yesterday");
  }
  return QLocale(QLocale::English).toString(date, QLocale::LongFormat);
}

auto MessageBodyFor(const Quotient::RoomMessageEvent* message) -> QString {
  if (message == nullptr) {
    return {};
  }
  if (message->isRedacted()) {
    return QStringLiteral("[Message deleted]");
  }
  const QString body = message->plainBody();
  switch (message->msgtype()) {
    case Quotient::RoomMessageEvent::MsgType::Image:
      return body.isEmpty() ? QStringLiteral("[Image]") : QStringLiteral("[Image] %1").arg(body);
    case Quotient::RoomMessageEvent::MsgType::File:
      return body.isEmpty() ? QStringLiteral("[File]") : QStringLiteral("[File] %1").arg(body);
    case Quotient::RoomMessageEvent::MsgType::Location:
      return body.isEmpty() ? QStringLiteral("[Location]")
                            : QStringLiteral("[Location] %1").arg(body);
    case Quotient::RoomMessageEvent::MsgType::Video:
      return body.isEmpty() ? QStringLiteral("[Video]") : QStringLiteral("[Video] %1").arg(body);
    case Quotient::RoomMessageEvent::MsgType::Audio:
      return body.isEmpty() ? QStringLiteral("[Audio]") : QStringLiteral("[Audio] %1").arg(body);
    case Quotient::RoomMessageEvent::MsgType::Emote:
      return body.isEmpty() ? QStringLiteral("[Emote]") : QStringLiteral("* %1").arg(body);
    case Quotient::RoomMessageEvent::MsgType::Notice:
      return body.isEmpty() ? QStringLiteral("[Notice]") : QStringLiteral("[Notice] %1").arg(body);
    case Quotient::RoomMessageEvent::MsgType::Text:
    case Quotient::RoomMessageEvent::MsgType::Unknown:
      return body;
  }
  return body;
}

auto MessagePreviewFor(const Quotient::RoomMessageEvent* message) -> QString {
  return MessageBodyFor(message).simplified();
}

class RoomItemDelegate final : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;

  auto sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const -> QSize override {
    return QSize(0, 76);
  }

  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const auto& theme = AppTheme();
    const QRect item_rect = option.rect.adjusted(6, 3, -6, -3);
    const bool selected = option.state.testFlag(QStyle::State_Selected);
    const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
    const QColor text = AppTheme().palette.color(QPalette::WindowText);
    QColor secondary = SecondaryColor(text);
    QColor name_color = text;
    QColor snippet_color = secondary;
    QColor row_color;

    if (selected) {
      row_color = theme.primaryColor;
      name_color = theme.primaryColorForeground;
      snippet_color = theme.primaryColorForeground;
      snippet_color.setAlpha(200);
    } else if (hovered) {
      row_color = theme.backgroundColorMain3;
    }

    if (row_color.isValid() && row_color.alpha() > 0) {
      painter->setPen(Qt::NoPen);
      painter->setBrush(row_color);
      painter->drawRoundedRect(item_rect, 8, 8);
    }

    constexpr int avatar_size = 36;
    const QRect avatar_rect(item_rect.left() + 8,
                            item_rect.top() + (item_rect.height() - avatar_size) / 2, avatar_size,
                            avatar_size);
    QColor avatar_color = index.data(kRoomColorRole).value<QColor>();
    if (!avatar_color.isValid()) {
      avatar_color = theme.primaryColor;
    }
    painter->setPen(Qt::NoPen);
    painter->setBrush(avatar_color);
    painter->drawEllipse(avatar_rect);
    painter->setFont(theme.fontBold);
    painter->setPen(theme.primaryColorForeground);
    painter->drawText(avatar_rect, Qt::AlignCenter, index.data(kRoomInitialsRole).toString());

    const int text_left = avatar_rect.right() + 12;
    const int text_right = item_rect.right() - 8;
    const QRect name_rect(text_left, item_rect.top() + 8, std::max(0, text_right - text_left), 20);
    const QRect snippet_rect(text_left, item_rect.top() + 34, std::max(0, text_right - text_left),
                             18);

    QFont name_font = theme.fontBold;
    painter->setFont(name_font);
    const QFontMetrics name_metrics(name_font);
    const QFont caption_font = theme.fontCaption;
    const QFontMetrics caption_metrics(caption_font);
    const QString time_text = index.data(kRoomTimestampRole).toString();
    const int time_width =
        time_text.isEmpty() ? 0 : caption_metrics.horizontalAdvance(time_text) + 6;
    int name_width = name_rect.width();
    if (time_width > 0) {
      const QRect time_rect(text_right - time_width, name_rect.top(), time_width,
                            name_rect.height());
      painter->setFont(caption_font);
      painter->setPen(selected ? theme.primaryColorForeground : secondary);
      painter->drawText(time_rect, Qt::AlignRight | Qt::AlignVCenter, time_text);
      name_width = std::max(0, time_rect.left() - name_rect.left() - 6);
    }
    painter->setFont(name_font);
    painter->setPen(name_color);
    painter->drawText(name_rect, Qt::AlignLeft | Qt::AlignVCenter,
                      name_metrics.elidedText(index.data(Qt::DisplayRole).toString(),
                                              Qt::ElideRight, name_width));

    const int unread = index.data(kRoomUnreadRole).toInt();
    int snippet_width = snippet_rect.width();
    if (unread > 0) {
      const QString badge_text = unread > 99 ? QStringLiteral("99+") : QString::number(unread);
      const QFont badge_font = theme.fontBold;
      const QFontMetrics badge_metrics(badge_font);
      const int badge_width = std::max(20, badge_metrics.horizontalAdvance(badge_text) + 10);
      constexpr int badge_height = 18;
      const QRect badge_rect(text_right - badge_width, item_rect.bottom() - badge_height - 7,
                             badge_width, badge_height);
      const QColor badge_color = selected ? theme.primaryColorForeground : theme.primaryColor;
      const QColor badge_text_color = selected ? theme.primaryColor : theme.primaryColorForeground;
      painter->setPen(Qt::NoPen);
      painter->setBrush(badge_color);
      painter->drawRoundedRect(badge_rect, 9, 9);
      painter->setFont(badge_font);
      painter->setPen(badge_text_color);
      painter->drawText(badge_rect, Qt::AlignCenter, badge_text);
      snippet_width = std::max(0, badge_rect.left() - snippet_rect.left() - 6);
    }

    const QFont snippet_font = theme.fontRegular;
    const QFontMetrics snippet_metrics(snippet_font);
    painter->setFont(snippet_font);
    painter->setPen(snippet_color);
    painter->drawText(snippet_rect, Qt::AlignLeft | Qt::AlignVCenter,
                      snippet_metrics.elidedText(index.data(kRoomPreviewRole).toString(),
                                                 Qt::ElideRight, snippet_width));
    painter->restore();
  }
};

class ComposerEdit final : public QTextEdit {
 public:
  explicit ComposerEdit(QWidget* parent = nullptr) : QTextEdit(parent) {
    setAcceptRichText(false);
    setTabChangesFocus(true);
    setFrameShape(QFrame::NoFrame);
  }

  std::function<void()> on_send;

 protected:
  void keyPressEvent(QKeyEvent* event) override {
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        !event->modifiers().testFlag(Qt::ShiftModifier)) {
      if (on_send) {
        on_send();
      }
      event->accept();
      return;
    }
    QTextEdit::keyPressEvent(event);
  }
};

struct MessagePresentation {
  QString author;
  QString body;
  QString meta;
  QString initials;
  QColor avatar_color;
  bool own = false;
  bool show_header = true;
  bool pending = false;
  bool failed = false;
};

auto CreateMessageWidget(const MessagePresentation& message, const QColor& text_color,
                         QWidget* parent) -> QWidget* {
  const auto& theme = AppTheme();
  const QColor secondary = SecondaryColor(text_color);

  auto* row = new QWidget(parent);
  auto* row_layout = new QHBoxLayout(row);
  row_layout->setContentsMargins(0, 0, 0, 0);
  row_layout->setSpacing(10);

  auto* message_column = new QWidget(row);
  message_column->setMaximumWidth(620);
  message_column->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
  auto* column_layout = new QVBoxLayout(message_column);
  column_layout->setContentsMargins(0, 0, 0, 0);
  column_layout->setSpacing(3);

  if (message.show_header && !message.own) {
    auto* author_label = new QLabel(message.author, message_column);
    author_label->setFont(theme.fontBold);
    author_label->setTextFormat(Qt::PlainText);
    author_label->setStyleSheet(
        QStringLiteral("background: transparent; color: %1;").arg(CssColor(secondary)));
    column_layout->addWidget(author_label, 0, Qt::AlignLeft);
  }

  auto* bubble = new QFrame(message_column);
  bubble->setObjectName(QStringLiteral("messageBubble"));
  bubble->setAttribute(Qt::WA_StyledBackground, true);
  auto* bubble_layout = new QVBoxLayout(bubble);
  bubble_layout->setContentsMargins(12, 8, 12, 8);

  auto* body_label = new QLabel(message.body, bubble);
  body_label->setWordWrap(true);
  body_label->setTextFormat(Qt::PlainText);
  body_label->setTextInteractionFlags(Qt::TextSelectableByMouse);
  body_label->setFont(theme.fontRegular);
  const QFontMetrics body_metrics(theme.fontRegular);
  int body_width = 0;
  for (const QString& line : message.body.split(QLatin1Char('\n'))) {
    body_width = std::max(body_width, body_metrics.horizontalAdvance(line));
  }
  body_label->setFixedWidth(qBound(80, body_width + 4, 520));
  const QColor body_color = message.own ? theme.primaryColorForeground : text_color;
  body_label->setStyleSheet(
      QStringLiteral("background: transparent; color: %1;").arg(CssColor(body_color)));
  bubble_layout->addWidget(body_label);

  QColor bubble_color = message.own ? theme.primaryColor : theme.backgroundColorMain3;
  if (message.failed) {
    bubble_color = theme.statusColorError;
  } else if (message.pending) {
    bubble_color.setAlpha(180);
  }
  bubble->setStyleSheet(QStringLiteral("QFrame#messageBubble { background-color: %1; "
                                       "border-radius: 12px; }")
                            .arg(CssColor(bubble_color)));
  column_layout->addWidget(bubble, 0, message.own ? Qt::AlignRight : Qt::AlignLeft);

  if (!message.meta.isEmpty()) {
    auto* meta_label = new QLabel(message.meta, message_column);
    meta_label->setFont(theme.fontCaption);
    const QColor meta_color = message.failed ? theme.statusColorError : secondary;
    meta_label->setStyleSheet(
        QStringLiteral("background: transparent; color: %1;").arg(CssColor(meta_color)));
    column_layout->addWidget(meta_label, 0, message.own ? Qt::AlignRight : Qt::AlignLeft);
  }

  if (!message.own) {
    auto* avatar = new QLabel(message.initials, row);
    avatar->setFixedSize(32, 32);
    avatar->setAlignment(Qt::AlignCenter);
    avatar->setFont(theme.fontBold);
    avatar->setStyleSheet(
        QStringLiteral("background-color: %1; color: %2; border-radius: 16px;")
            .arg(CssColor(message.avatar_color), CssColor(theme.primaryColorForeground)));
    row_layout->addWidget(avatar, 0, Qt::AlignTop);
    row_layout->addWidget(message_column, 0);
    row_layout->addStretch(1);
  } else {
    row_layout->addStretch(1);
    row_layout->addWidget(message_column, 0);
  }
  return row;
}

auto CreateDateSeparator(const QDate& date, const QColor& text_color, QWidget* parent) -> QWidget* {
  auto* separator = new QWidget(parent);
  auto* layout = new QHBoxLayout(separator);
  layout->setContentsMargins(0, 6, 0, 6);
  auto* label = new QLabel(FormatDayLabel(date), separator);
  label->setFont(AppTheme().fontCaption);
  label->setStyleSheet(QStringLiteral("color: %1; background: transparent;")
                           .arg(CssColor(SecondaryColor(text_color))));
  layout->addStretch(1);
  layout->addWidget(label);
  layout->addStretch(1);
  return separator;
}

}  // namespace

MatrixChatPage::MatrixChatPage(QWidget* parent) : QWidget(parent) {
  setObjectName(QStringLiteral("matrixChatPage"));
  setAttribute(Qt::WA_StyledBackground, true);

  auto* root_layout = new QVBoxLayout(this);
  root_layout->setContentsMargins(0, 0, 0, 0);
  root_layout->setSpacing(0);
  view_stack_ = new QStackedWidget(this);
  root_layout->addWidget(view_stack_);

  // MainWindow (and therefore this page) is constructed before Application installs the
  // Qlementine dark theme. Build the UI on the first event-loop turn so the themed colours
  // and fonts are final; otherwise the page caches the default light theme.
  QTimer::singleShot(0, this, [this]() { InitializeUi(); });
}

void MatrixChatPage::InitializeUi() {
  if (ui_initialized_) {
    return;
  }
  ui_initialized_ = true;

  BuildAuthView();
  BuildChatView();
  view_stack_->setCurrentWidget(auth_view_);

  connect(connect_button_, &QPushButton::clicked, this, [this]() { Connect(); });
  connect(sso_button_, &QPushButton::clicked, this, [this]() { ConnectWithSso(); });
  connect(password_edit_, &QLineEdit::returnPressed, this, [this]() { Connect(); });
  connect(room_list_, &QListWidget::currentItemChanged, this,
          [this](QListWidgetItem*, QListWidgetItem*) { OnRoomSelected(); });
  connect(room_search_, &QLineEdit::textChanged, this, [this](const QString&) { FilterRooms(); });
  connect(message_edit_, &QTextEdit::textChanged, this, [this]() { UpdateComposerState(); });
  connect(send_button_, &QPushButton::clicked, this, [this]() { SendMessage(); });

  if (backend_client_ != nullptr && backend_client_->HasAccessToken() &&
      !backend_client_->BaseUrl().trimmed().isEmpty()) {
    RequestBrokerToken();
  }
  RestoreSession();
}

MatrixChatPage::~MatrixChatPage() {
  if (connection_ != nullptr) {
    connection_->stopSync();
  }
}

void MatrixChatPage::BuildAuthView() {
  const auto& theme = AppTheme();
  const QColor text = AppTheme().palette.color(QPalette::WindowText);
  const QColor secondary = SecondaryColor(text);

  auth_view_ = new QWidget(this);
  auth_view_->setObjectName(QStringLiteral("matrixAuthView"));
  auth_view_->setAttribute(Qt::WA_StyledBackground, true);
  auth_view_->setStyleSheet(QStringLiteral("QWidget#matrixAuthView { background-color: %1; }")
                                .arg(CssColor(theme.backgroundColorMain1)));
  auto* auth_layout = new QVBoxLayout(auth_view_);
  auth_layout->setContentsMargins(24, 24, 24, 24);
  auth_layout->setSpacing(0);

  auto* card = new QFrame(auth_view_);
  card->setObjectName(QStringLiteral("matrixAuthCard"));
  card->setAttribute(Qt::WA_StyledBackground, true);
  card->setMinimumWidth(420);
  card->setMaximumWidth(560);
  card->setStyleSheet(QStringLiteral("QFrame#matrixAuthCard { background-color: %1; "
                                     "border: 1px solid %2; border-radius: 16px; }")
                          .arg(CssColor(theme.backgroundColorMain2), CssColor(theme.borderColor)));
  auto* card_layout = new QVBoxLayout(card);
  card_layout->setContentsMargins(30, 28, 30, 28);
  card_layout->setSpacing(14);

  auto* title = new QLabel(QStringLiteral("Chat"), card);
  title->setFont(theme.fontH3);
  auto* subtitle = new QLabel(
      QStringLiteral("Your CppWiki login opens Matrix automatically. The manual sign-in below "
                     "is only a fallback."),
      card);
  subtitle->setWordWrap(true);
  subtitle->setStyleSheet(
      QStringLiteral("background: transparent; color: %1;").arg(CssColor(secondary)));
  card_layout->addWidget(title);
  card_layout->addWidget(subtitle);

  homeserver_edit_ = new QLineEdit(card);
  homeserver_edit_->setPlaceholderText(QStringLiteral("https://matrix.example.com"));
  homeserver_edit_->setClearButtonEnabled(true);
  user_edit_ = new QLineEdit(card);
  user_edit_->setPlaceholderText(QStringLiteral("@user:example.com"));
  password_edit_ = new QLineEdit(card);
  password_edit_->setEchoMode(QLineEdit::Password);
  password_edit_->setPlaceholderText(QStringLiteral("Password"));

  auto* form = new QFormLayout();
  form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
  form->setHorizontalSpacing(14);
  form->setVerticalSpacing(10);
  form->addRow(QStringLiteral("Homeserver"), homeserver_edit_);
  form->addRow(QStringLiteral("User ID"), user_edit_);
  form->addRow(QStringLiteral("Password"), password_edit_);
  card_layout->addLayout(form);

  connect_button_ = new QPushButton(QStringLiteral("Connect"), card);
  sso_button_ = new QPushButton(QStringLiteral("Sign in with SSO"), card);
  auto* button_row = new QHBoxLayout();
  button_row->setContentsMargins(0, 0, 0, 0);
  button_row->addWidget(sso_button_);
  button_row->addStretch(1);
  button_row->addWidget(connect_button_);
  card_layout->addLayout(button_row);

  status_label_ = new QLabel(
      QStringLiteral("Enter a Matrix homeserver, user id and password, or use Sign in with SSO "
                     "and finish the login in your browser."),
      card);
  status_label_->setWordWrap(true);
  status_label_->setStyleSheet(
      QStringLiteral("background: transparent; color: %1;").arg(CssColor(secondary)));
  card_layout->addWidget(status_label_);

  auth_layout->addStretch(1);
  auth_layout->addWidget(card, 0, Qt::AlignHCenter);
  auth_layout->addStretch(1);
  view_stack_->addWidget(auth_view_);
}

void MatrixChatPage::BuildChatView() {
  const auto& theme = AppTheme();
  const QColor text = AppTheme().palette.color(QPalette::WindowText);
  const QColor secondary = SecondaryColor(text);

  chat_view_ = new QWidget(this);
  chat_view_->setObjectName(QStringLiteral("matrixChatView"));
  chat_view_->setAttribute(Qt::WA_StyledBackground, true);
  chat_view_->setStyleSheet(QStringLiteral("QWidget#matrixChatView { background-color: %1; }")
                                .arg(CssColor(theme.backgroundColorMain1)));
  auto* chat_layout = new QHBoxLayout(chat_view_);
  chat_layout->setContentsMargins(0, 0, 0, 0);
  chat_layout->setSpacing(0);

  auto* splitter = new QSplitter(Qt::Horizontal, chat_view_);
  splitter->setObjectName(QStringLiteral("matrixChatSplitter"));
  splitter->setChildrenCollapsible(false);
  splitter->setHandleWidth(1);

  auto* room_panel = new QFrame(splitter);
  room_panel->setObjectName(QStringLiteral("matrixRoomPanel"));
  room_panel->setAttribute(Qt::WA_StyledBackground, true);
  room_panel->setMinimumWidth(260);
  room_panel->setMaximumWidth(360);
  room_panel->setStyleSheet(
      QStringLiteral("QFrame#matrixRoomPanel { background-color: %1; "
                     "border-right: 1px solid %2; }")
          .arg(CssColor(theme.backgroundColorMain2), CssColor(theme.borderColor)));
  auto* room_layout = new QVBoxLayout(room_panel);
  room_layout->setContentsMargins(0, 0, 0, 0);
  room_layout->setSpacing(0);

  auto* room_header = new QWidget(room_panel);
  auto* room_header_layout = new QVBoxLayout(room_header);
  room_header_layout->setContentsMargins(18, 18, 18, 10);
  room_header_layout->setSpacing(5);
  auto* room_heading = new QLabel(QStringLiteral("Chat"), room_header);
  room_heading->setFont(theme.fontH4);
  room_header_layout->addWidget(room_heading);
  account_label_ = new QLabel(room_header);
  account_label_->setFont(theme.fontCaption);
  account_label_->setStyleSheet(
      QStringLiteral("background: transparent; color: %1;").arg(CssColor(secondary)));
  account_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  room_header_layout->addWidget(account_label_);
  room_search_ = new QLineEdit(room_header);
  room_search_->setPlaceholderText(QStringLiteral("Search rooms"));
  room_search_->setClearButtonEnabled(true);
  room_header_layout->addWidget(room_search_);
  room_layout->addWidget(room_header);

  room_empty_label_ = new QLabel(QStringLiteral("No rooms yet"), room_panel);
  room_empty_label_->setAlignment(Qt::AlignCenter);
  room_empty_label_->setWordWrap(true);
  room_empty_label_->setStyleSheet(
      QStringLiteral("background: transparent; color: %1;").arg(CssColor(secondary)));
  room_layout->addWidget(room_empty_label_);

  room_list_ = new QListWidget(room_panel);
  room_list_->setObjectName(QStringLiteral("matrixRoomList"));
  room_list_->setFrameShape(QFrame::NoFrame);
  room_list_->setSelectionMode(QAbstractItemView::SingleSelection);
  room_list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  room_list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  room_list_->setUniformItemSizes(true);
  room_list_->setMouseTracking(true);
  room_list_->setSpacing(2);
  room_list_->setItemDelegate(new RoomItemDelegate(room_list_));
  room_list_->setStyleSheet(
      QStringLiteral("QListWidget#matrixRoomList { background: transparent; border: none; }"));
  room_list_->viewport()->setStyleSheet(QStringLiteral("background: transparent;"));
  room_layout->addWidget(room_list_, 1);

  auto* conversation_panel = new QFrame(splitter);
  conversation_panel->setObjectName(QStringLiteral("matrixConversationPanel"));
  conversation_panel->setAttribute(Qt::WA_StyledBackground, true);
  conversation_panel->setMinimumWidth(400);
  conversation_panel->setStyleSheet(
      QStringLiteral("QFrame#matrixConversationPanel { background-color: %1; }")
          .arg(CssColor(theme.backgroundColorMain1)));
  auto* conversation_layout = new QVBoxLayout(conversation_panel);
  conversation_layout->setContentsMargins(0, 0, 0, 0);
  conversation_layout->setSpacing(0);

  auto* conversation_header = new QWidget(conversation_panel);
  auto* conversation_header_layout = new QVBoxLayout(conversation_header);
  conversation_header_layout->setContentsMargins(24, 18, 24, 12);
  conversation_header_layout->setSpacing(4);
  room_title_label_ = new QLabel(QStringLiteral("Select a chat"), conversation_header);
  room_title_label_->setFont(theme.fontH4);
  room_title_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  room_meta_label_ = new QLabel(conversation_header);
  room_meta_label_->setFont(theme.fontCaption);
  room_meta_label_->setWordWrap(true);
  room_meta_label_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  room_meta_label_->setStyleSheet(
      QStringLiteral("background: transparent; color: %1;").arg(CssColor(secondary)));
  conversation_header_layout->addWidget(room_title_label_);
  conversation_header_layout->addWidget(room_meta_label_);
  conversation_layout->addWidget(conversation_header);

  message_scroll_ = new QScrollArea(conversation_panel);
  message_scroll_->setObjectName(QStringLiteral("matrixMessageScroll"));
  message_scroll_->setWidgetResizable(true);
  message_scroll_->setFrameShape(QFrame::NoFrame);
  message_scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  message_scroll_->setStyleSheet(
      QStringLiteral("QScrollArea#matrixMessageScroll { background: transparent; border: none; }"));
  message_scroll_->viewport()->setStyleSheet(QStringLiteral("background: transparent;"));
  message_container_ = new QWidget(message_scroll_);
  message_container_->setObjectName(QStringLiteral("matrixMessageContainer"));
  message_container_->setStyleSheet(QStringLiteral("background: transparent;"));
  message_layout_ = new QVBoxLayout(message_container_);
  message_layout_->setContentsMargins(24, 8, 24, 12);
  message_layout_->setSpacing(10);
  message_scroll_->setWidget(message_container_);
  conversation_layout->addWidget(message_scroll_, 1);

  auto* composer_wrapper = new QWidget(conversation_panel);
  auto* composer_wrapper_layout = new QVBoxLayout(composer_wrapper);
  composer_wrapper_layout->setContentsMargins(20, 8, 20, 4);
  composer_wrapper_layout->setSpacing(0);
  auto* composer_frame = new QFrame(composer_wrapper);
  composer_frame->setObjectName(QStringLiteral("matrixComposer"));
  composer_frame->setAttribute(Qt::WA_StyledBackground, true);
  composer_frame->setStyleSheet(
      QStringLiteral("QFrame#matrixComposer { background-color: %1; "
                     "border: 1px solid %2; border-radius: 12px; }")
          .arg(CssColor(theme.backgroundColorMain2), CssColor(theme.borderColor)));
  auto* composer_layout = new QHBoxLayout(composer_frame);
  composer_layout->setContentsMargins(12, 8, 8, 8);
  composer_layout->setSpacing(8);
  auto* composer = new ComposerEdit(composer_frame);
  composer->on_send = [this]() { SendMessage(); };
  message_edit_ = composer;
  message_edit_->setPlaceholderText(QStringLiteral("Select a chat to start messaging"));
  message_edit_->setEnabled(false);
  message_edit_->setFixedHeight(48);
  message_edit_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  message_edit_->setStyleSheet(QStringLiteral("QTextEdit { background: transparent; border: none; "
                                              "color: %1; padding: 2px; }")
                                   .arg(CssColor(text)));
  composer_layout->addWidget(message_edit_, 1);
  send_button_ = new QPushButton(QStringLiteral("Send"), composer_frame);
  send_button_->setEnabled(false);
  send_button_->setCursor(Qt::PointingHandCursor);
  send_button_->setStyleSheet(
      QStringLiteral("QPushButton { background-color: %1; color: %2; border: none; "
                     "border-radius: 8px; padding: 8px 16px; font-weight: 600; } "
                     "QPushButton:hover { background-color: %3; } "
                     "QPushButton:pressed { background-color: %4; } "
                     "QPushButton:disabled { background-color: %5; color: %6; }")
          .arg(CssColor(theme.primaryColor), CssColor(theme.primaryColorForeground),
               CssColor(theme.primaryColorHovered), CssColor(theme.primaryColorPressed),
               CssColor(theme.primaryColorDisabled),
               CssColor(theme.primaryColorForegroundDisabled)));
  composer_layout->addWidget(send_button_, 0, Qt::AlignBottom);
  composer_wrapper_layout->addWidget(composer_frame);
  conversation_layout->addWidget(composer_wrapper);

  chat_status_label_ = new QLabel(conversation_panel);
  chat_status_label_->setWordWrap(true);
  chat_status_label_->setFont(theme.fontCaption);
  chat_status_label_->setStyleSheet(
      QStringLiteral("background: transparent; color: %1;").arg(CssColor(secondary)));
  chat_status_label_->setVisible(false);
  auto* status_wrapper = new QWidget(conversation_panel);
  auto* status_wrapper_layout = new QVBoxLayout(status_wrapper);
  status_wrapper_layout->setContentsMargins(24, 0, 24, 12);
  status_wrapper_layout->addWidget(chat_status_label_);
  conversation_layout->addWidget(status_wrapper);

  splitter->addWidget(room_panel);
  splitter->addWidget(conversation_panel);
  splitter->setStretchFactor(0, 0);
  splitter->setStretchFactor(1, 1);
  splitter->setSizes({300, 900});
  chat_layout->addWidget(splitter);
  view_stack_->addWidget(chat_view_);
}

void MatrixChatPage::ShowAuthView() {
  if (view_stack_ != nullptr && auth_view_ != nullptr) {
    view_stack_->setCurrentWidget(auth_view_);
  }
}

void MatrixChatPage::ShowChatView() {
  if (view_stack_ != nullptr && chat_view_ != nullptr) {
    view_stack_->setCurrentWidget(chat_view_);
  }
}

void MatrixChatPage::SetBackendClient(backend::BackendClient* backend) {
  backend_client_ = backend;
  if (!ui_initialized_) {
    return;
  }
  if (backend_client_ != nullptr && backend_client_->HasAccessToken() &&
      !backend_client_->BaseUrl().trimmed().isEmpty()) {
    RequestBrokerToken();
  }
}

auto MatrixChatPage::DeviceId() const -> QString {
  QSettings settings;
  QString device_id = settings.value(QStringLiteral("chat/matrixDeviceId")).toString();
  if (device_id.size() < 10) {
    device_id = QStringLiteral("cppwiki-") +
                QUuid::createUuid().toString(QUuid::WithoutBraces).remove(QLatin1Char('-'));
    settings.setValue(QStringLiteral("chat/matrixDeviceId"), device_id);
  }
  return device_id;
}

void MatrixChatPage::RequestBrokerToken(bool force) {
  if (!ui_initialized_ || backend_client_ == nullptr || broker_request_in_flight_) {
    return;
  }
  if (!force && connection_ != nullptr && connection_->isLoggedIn()) {
    return;
  }
  if (!backend_client_->HasAccessToken() || backend_client_->BaseUrl().trimmed().isEmpty()) {
    return;
  }

  broker_request_in_flight_ = true;
  backend_client_->RequestMatrixToken(
      DeviceId(), [this](bool ok, const backend::MatrixTokenResult& result, const QString& error) {
        broker_request_in_flight_ = false;
        if (!ok) {
          SetStatus(
              QStringLiteral("Could not open Matrix chat from the CppWiki session: %1").arg(error));
          return;
        }
        ApplyBrokerToken(result);
      });
}

void MatrixChatPage::HandleAuthTokenChanged(const QString& access_token) {
  if (!ui_initialized_) {
    return;
  }
  if (!access_token.trimmed().isEmpty()) {
    RequestBrokerToken();
    return;
  }

  const QString session_id = broker_session_id_;
  broker_session_id_.clear();
  QSettings().remove(QStringLiteral("chat/matrixSessionId"));
  RevokeBrokerSession(session_id);

  const QString user_id =
      connection_ != nullptr ? connection_->userId() : user_edit_->text().trimmed();
  const QString device_id = connection_ != nullptr ? connection_->deviceId()
                                                   : Quotient::AccountSettings(user_id).deviceId();
  ++connection_generation_;
  if (connection_ != nullptr) {
    DisconnectConnection();
  } else {
    CleanupLocalAccount(user_id, device_id);
  }
  ResetForConnect();
  SetStatus(QStringLiteral("Signed out of CppWiki; Matrix chat is disconnected."));
  connect_button_->setEnabled(true);
  sso_button_->setEnabled(true);
}

void MatrixChatPage::RevokeBrokerSession(const QString& session_id) {
  if (session_id.trimmed().isEmpty() || backend_client_ == nullptr) {
    return;
  }
  backend_client_->RevokeMatrixToken(session_id, [](bool, const QString&) {});
}

void MatrixChatPage::DisconnectConnection() {
  Quotient::Connection* active = connection_;
  connection_ = nullptr;
  if (active == nullptr) {
    return;
  }
  if (!active->isLoggedIn()) {
    const QString user_id = active->userId();
    const QString device_id = active->deviceId();
    active->deleteLater();
    CleanupLocalAccount(user_id, device_id);
    return;
  }

  // libQuotient's logout() calls Matrix /logout and removes the keychain entry, the account
  // settings and the local database. If the token has already been revoked server-side it
  // treats the Unauthorized response as a successful logout; on a real failure the future is
  // cancelled and we still clear local state so a stale session cannot be restored.
  auto* watcher = new QFutureWatcher<void>(this);
  connect(watcher, &QFutureWatcher<void>::finished, this, [this, active, watcher]() {
    if (watcher->isCanceled()) {
      CleanupLocalAccount(active->userId(), active->deviceId());
      active->deleteLater();
    }
    watcher->deleteLater();
  });
  watcher->setFuture(active->logout());
}

void MatrixChatPage::CleanupLocalAccount(const QString& user_id, const QString& device_id) {
  if (user_id.isEmpty()) {
    return;
  }
  const auto delete_keychain_entry = [](const QString& key) {
    auto* job = new QKeychain::DeletePasswordJob(qAppName());
    job->setAutoDelete(true);
    job->setKey(key);
    job->start();
  };
  delete_keychain_entry(user_id);
  delete_keychain_entry(user_id + QStringLiteral("-Pickle"));

  Quotient::AccountSettingsGroup accounts;
  accounts.remove(user_id);

  if (!device_id.isEmpty()) {
    QString mxid_for_db = user_id;
    mxid_for_db.replace(QLatin1Char(':'), QLatin1Char('_'));
    const QString database_dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) +
                                 QLatin1Char('/') + mxid_for_db + QLatin1Char('/') + device_id;
    QDir(database_dir).removeRecursively();
  }
}

void MatrixChatPage::ApplyBrokerToken(const backend::MatrixTokenResult& result) {
  const QUrl homeserver(result.homeserver_url);
  if (!homeserver.isValid() || homeserver.host().isEmpty() || result.user_id.isEmpty() ||
      result.device_id.isEmpty() || result.access_token.isEmpty()) {
    SetStatus(QStringLiteral("The CppWiki backend returned an incomplete Matrix session."));
    return;
  }
  homeserver_edit_->setText(result.homeserver_url);
  user_edit_->setText(result.user_id);
  password_edit_->clear();
  if (!broker_session_id_.isEmpty() && broker_session_id_ != result.session_id) {
    RevokeBrokerSession(broker_session_id_);
  }
  broker_session_id_ = result.session_id;
  if (broker_session_id_.isEmpty()) {
    QSettings().remove(QStringLiteral("chat/matrixSessionId"));
  } else {
    QSettings().setValue(QStringLiteral("chat/matrixSessionId"), broker_session_id_);
  }
  const std::uint64_t generation = ++connection_generation_;
  SetStatus(QStringLiteral("Connecting with the CppWiki session..."));
  ResetForConnect();
  auto* active = CreateConnection(generation, homeserver);
  active->assumeIdentity(result.user_id, result.device_id, result.access_token);

  if (!result.expires_at.isEmpty()) {
    const QDateTime expires = QDateTime::fromString(result.expires_at, Qt::ISODateWithMs);
    if (expires.isValid()) {
      const qint64 remaining = QDateTime::currentDateTimeUtc().msecsTo(expires);
      if (remaining > 0) {
        const qint64 delay = std::max<qint64>(1000, remaining - 60000);
        const auto delay_ms =
            static_cast<int>(std::min<qint64>(delay, std::numeric_limits<int>::max()));
        QTimer::singleShot(delay_ms, this, [this, generation]() {
          if (generation == connection_generation_) {
            RequestBrokerToken(true);
          }
        });
      }
    }
  }
}

void MatrixChatPage::SetStatus(const QString& message) {
  if (status_label_ != nullptr) {
    status_label_->setText(message);
  }
  if (chat_status_label_ != nullptr) {
    chat_status_label_->setText(message);
    chat_status_label_->setVisible(!message.trimmed().isEmpty());
  }
}

void MatrixChatPage::RestoreSession() {
  Quotient::AccountSettingsGroup accounts;
  const QStringList account_names = accounts.accountNames();
  if (account_names.isEmpty()) {
    return;
  }
  Quotient::AccountSettings account(account_names.first());
  const QUrl homeserver = account.homeserver();
  const QString user_id = account.userId();
  const QString device_id = account.deviceId();
  broker_session_id_ = QSettings().value(QStringLiteral("chat/matrixSessionId")).toString();
  if (homeserver.isEmpty() || user_id.isEmpty() || device_id.isEmpty()) {
    return;
  }

  auto* job = new QKeychain::ReadPasswordJob(qAppName(), this);
  job->setKey(user_id);
  connect(job, &QKeychain::Job::finished, this, [this, job, homeserver, user_id, device_id]() {
    if (job->error() != QKeychain::Error::NoError) {
      return;
    }
    const QString access = QString::fromUtf8(job->binaryData());
    if (access.isEmpty()) {
      return;
    }
    if (broker_request_in_flight_ || connection_ != nullptr ||
        (backend_client_ != nullptr && backend_client_->HasAccessToken())) {
      // The CppWiki session owns the Matrix identity; do not let a manual session saved in
      // the keychain override the brokered one.
      return;
    }
    homeserver_edit_->setText(homeserver.toString());
    user_edit_->setText(user_id);
    const std::uint64_t generation = ++connection_generation_;
    SetStatus(QStringLiteral("Restoring Matrix session..."));
    ResetForConnect();
    auto* active = CreateConnection(generation, homeserver);
    active->assumeIdentity(user_id, device_id, access);
  });
  job->start();
}

void MatrixChatPage::ResetForConnect() {
  connect_button_->setEnabled(false);
  sso_button_->setEnabled(false);
  ShowAuthView();
  selected_room_id_.clear();
  for (const auto& room_connection : room_connections_) {
    QObject::disconnect(room_connection);
  }
  room_connections_.clear();
  {
    const QSignalBlocker blocker(room_list_);
    room_list_->clear();
  }
  {
    const QSignalBlocker blocker(room_search_);
    room_search_->clear();
  }
  if (room_empty_label_ != nullptr) {
    room_empty_label_->setText(QStringLiteral("No rooms yet"));
    room_empty_label_->setVisible(true);
  }
  ClearMessageList();
  room_title_label_->setText(QStringLiteral("Select a chat"));
  room_meta_label_->clear();
  message_edit_->clear();
  message_edit_->setPlaceholderText(QStringLiteral("Select a chat to start messaging"));
  UpdateComposerState();
  if (connection_ != nullptr) {
    connection_->stopSync();
    connection_->deleteLater();
    connection_ = nullptr;
  }
  UpdateAccountLabel();
}

auto MatrixChatPage::CreateConnection(std::uint64_t generation, const QUrl& homeserver)
    -> Quotient::Connection* {
  connection_ = homeserver.isValid() && !homeserver.host().isEmpty()
                    ? new Quotient::Connection(homeserver, this)
                    : new Quotient::Connection(this);
  auto* active = connection_;
  connect(active, &Quotient::Connection::connected, this, [this, generation, active]() {
    if (generation != connection_generation_ || active != connection_) {
      return;
    }
    SetStatus(QStringLiteral("Connected as %1").arg(active->userId()));
    ShowChatView();
    UpdateAccountLabel();
    password_edit_->clear();
    Quotient::AccountSettings account(active->userId());
    account.setHomeserver(active->homeserver());
    account.setDeviceId(active->deviceId());
    account.setDeviceName(QStringLiteral("CppWiki"));
    account.setKeepLoggedIn(true);
    active->syncLoop(1000);
  });
  connect(active, &Quotient::Connection::loginError, this,
          [this, generation, active](const QString& message, const QString&) {
            if (generation != connection_generation_ || active != connection_) {
              return;
            }
            SetStatus(QStringLiteral("Matrix login failed: %1").arg(message));
            connect_button_->setEnabled(true);
            sso_button_->setEnabled(true);
            if (!active->isLoggedIn()) {
              ShowAuthView();
            }
          });
  connect(active, &Quotient::Connection::resolveError, this,
          [this, generation, active](const QString& error) {
            if (generation != connection_generation_ || active != connection_) {
              return;
            }
            SetStatus(QStringLiteral("Could not resolve the Matrix homeserver: %1").arg(error));
            connect_button_->setEnabled(true);
            sso_button_->setEnabled(true);
            if (!active->isLoggedIn()) {
              ShowAuthView();
            }
          });
  connect(active, &Quotient::Connection::syncError, this,
          [this, generation, active](const QString& message, const QString&) {
            if (generation != connection_generation_ || active != connection_) {
              return;
            }
            SetStatus(QStringLiteral("Matrix sync failed: %1").arg(message));
            connect_button_->setEnabled(true);
            sso_button_->setEnabled(true);
            if (!active->isLoggedIn()) {
              ShowAuthView();
            }
          });
  connect(active, &Quotient::Connection::syncDone, this, [this, generation, active]() {
    if (generation != connection_generation_ || active != connection_) {
      return;
    }
    RefreshRooms();
  });
  return active;
}

void MatrixChatPage::Connect() {
  const QString homeserver_text = homeserver_edit_->text().trimmed();
  const QString user = user_edit_->text().trimmed();
  const QString credential = password_edit_->text();
  if (homeserver_text.isEmpty() || user.isEmpty() || credential.isEmpty()) {
    SetStatus(QStringLiteral("Enter the Matrix homeserver URL, user id and password."));
    return;
  }
  const QUrl homeserver(homeserver_text);
  if (!homeserver.isValid() || homeserver.host().isEmpty()) {
    SetStatus(
        QStringLiteral("Enter a valid homeserver URL, for example "
                       "https://matrix.example.com."));
    return;
  }

  const std::uint64_t generation = ++connection_generation_;
  SetStatus(QStringLiteral("Connecting..."));
  ResetForConnect();
  auto* active = CreateConnection(generation, homeserver);
  active->setHomeserver(homeserver)
      .then([this, generation, active, user, credential](const QList<Quotient::LoginFlow>&) {
        if (generation != connection_generation_ || active != connection_) {
          return;
        }
        active->loginWithPassword(user, credential, QStringLiteral("CppWiki"));
      });
}

void MatrixChatPage::ConnectWithSso() {
  const QString homeserver_text = homeserver_edit_->text().trimmed();
  if (homeserver_text.isEmpty()) {
    SetStatus(QStringLiteral("Enter the Matrix homeserver URL first."));
    return;
  }
  const QUrl homeserver(homeserver_text);
  if (!homeserver.isValid() || homeserver.host().isEmpty()) {
    SetStatus(
        QStringLiteral("Enter a valid homeserver URL, for example "
                       "https://matrix.example.com."));
    return;
  }

  const std::uint64_t generation = ++connection_generation_;
  SetStatus(QStringLiteral("Opening SSO sign-in in the system browser..."));
  ResetForConnect();
  auto* active = CreateConnection(generation, homeserver);
  active->setHomeserver(homeserver);
  Quotient::SsoSession* session = active->prepareForSso(QStringLiteral("CppWiki"));
  if (!QDesktopServices::openUrl(session->ssoUrl())) {
    SetStatus(QStringLiteral("Could not open the SSO URL in the system browser."));
    active->deleteLater();
    connection_ = nullptr;
    connect_button_->setEnabled(true);
    sso_button_->setEnabled(true);
    return;
  }
}

void MatrixChatPage::RefreshRooms() {
  if (connection_ == nullptr) {
    return;
  }

  struct RoomRow {
    Quotient::Room* room = nullptr;
    QString name;
    QString preview;
    QString timestamp;
    QString topic;
    QString initials;
    QColor color;
    QDateTime last_timestamp;
    int unread = 0;
  };

  const QString previous = selected_room_id_;
  const QString query = room_search_ != nullptr ? room_search_->text().trimmed() : QString();
  std::vector<RoomRow> rows;
  const auto rooms = connection_->allRooms();
  rows.reserve(static_cast<std::size_t>(rooms.size()));
  for (Quotient::Room* room : rooms) {
    if (room == nullptr) {
      continue;
    }
    RoomRow row;
    row.room = room;
    row.name = room->displayName().isEmpty() ? room->id() : room->displayName();
    row.topic = room->topic();
    row.color = AvatarColor(room->id());
    row.initials = InitialsFor(row.name);

    const Quotient::RoomMessageEvent* last_message = nullptr;
    for (auto it = room->messageEvents().crbegin(); it != room->messageEvents().crend(); ++it) {
      const auto* message = Quotient::eventCast<const Quotient::RoomMessageEvent>(it->event());
      if (message != nullptr && !message->isRedacted()) {
        last_message = message;
        break;
      }
    }
    if (last_message == nullptr) {
      for (auto it = room->pendingEvents().rbegin(); it != room->pendingEvents().rend(); ++it) {
        const auto* message = Quotient::eventCast<const Quotient::RoomMessageEvent>(it->event());
        if (message != nullptr) {
          last_message = message;
          break;
        }
      }
    }
    row.preview = MessagePreviewFor(last_message);
    row.last_timestamp = last_message != nullptr ? last_message->originTimestamp() : QDateTime();
    row.timestamp = FormatRoomTimestamp(row.last_timestamp);

    const auto stats = room->unreadStats();
    row.unread = static_cast<int>(
        std::max<qsizetype>(0, std::max(stats.notableCount, stats.highlightCount)));
    if (room->id() == previous) {
      row.unread = 0;
    }
    rows.push_back(std::move(row));
  }

  std::sort(rows.begin(), rows.end(), [](const RoomRow& left, const RoomRow& right) {
    if (left.last_timestamp.isValid() != right.last_timestamp.isValid()) {
      return left.last_timestamp.isValid();
    }
    if (left.last_timestamp.isValid() && left.last_timestamp != right.last_timestamp) {
      return left.last_timestamp > right.last_timestamp;
    }
    return QString::localeAwareCompare(left.name, right.name) < 0;
  });

  QListWidgetItem* target = nullptr;
  QListWidgetItem* first_visible = nullptr;
  bool any_visible = false;
  {
    const QSignalBlocker blocker(room_list_);
    room_list_->clear();
    for (const auto& row : rows) {
      auto* item = new QListWidgetItem(row.name);
      item->setData(Qt::UserRole, row.room->id());
      item->setData(kRoomPreviewRole, row.preview);
      item->setData(kRoomTimestampRole, row.timestamp);
      item->setData(kRoomUnreadRole, row.unread);
      item->setData(kRoomInitialsRole, row.initials);
      item->setData(kRoomColorRole, row.color);
      item->setData(kRoomTopicRole, row.topic);
      item->setToolTip(row.topic.trimmed().isEmpty() ? row.name : row.topic);
      const bool matches = query.isEmpty() || row.name.contains(query, Qt::CaseInsensitive) ||
                           row.preview.contains(query, Qt::CaseInsensitive) ||
                           row.topic.contains(query, Qt::CaseInsensitive) ||
                           row.room->id().contains(query, Qt::CaseInsensitive);
      item->setHidden(!matches);
      room_list_->addItem(item);
      if (!matches) {
        continue;
      }
      any_visible = true;
      if (first_visible == nullptr) {
        first_visible = item;
      }
      if (row.room->id() == previous) {
        target = item;
      }
    }
    if (target == nullptr) {
      target = first_visible;
    }
    room_list_->setCurrentItem(target);
  }

  if (room_empty_label_ != nullptr) {
    room_empty_label_->setVisible(!any_visible);
    if (!any_visible) {
      room_empty_label_->setText(room_list_->count() == 0
                                     ? QStringLiteral("No rooms yet")
                                     : QStringLiteral("No rooms match your search"));
    }
  }
  OnRoomSelected();
}

void MatrixChatPage::FilterRooms() {
  if (room_list_ == nullptr) {
    return;
  }
  const QString query = room_search_ != nullptr ? room_search_->text().trimmed() : QString();
  QListWidgetItem* current = room_list_->currentItem();
  QListWidgetItem* first_visible = nullptr;
  bool any_visible = false;
  for (int row = 0; row < room_list_->count(); ++row) {
    QListWidgetItem* item = room_list_->item(row);
    if (item == nullptr) {
      continue;
    }
    const bool matches =
        query.isEmpty() || item->text().contains(query, Qt::CaseInsensitive) ||
        item->data(kRoomPreviewRole).toString().contains(query, Qt::CaseInsensitive) ||
        item->data(kRoomTopicRole).toString().contains(query, Qt::CaseInsensitive) ||
        item->data(Qt::UserRole).toString().contains(query, Qt::CaseInsensitive);
    item->setHidden(!matches);
    if (!matches) {
      continue;
    }
    any_visible = true;
    if (first_visible == nullptr) {
      first_visible = item;
    }
  }
  if (room_empty_label_ != nullptr) {
    room_empty_label_->setVisible(!any_visible);
    if (!any_visible) {
      room_empty_label_->setText(room_list_->count() == 0
                                     ? QStringLiteral("No rooms yet")
                                     : QStringLiteral("No rooms match your search"));
    }
  }
  if (current != nullptr && !current->isHidden()) {
    return;
  }
  {
    const QSignalBlocker blocker(room_list_);
    room_list_->setCurrentItem(first_visible);
  }
  OnRoomSelected();
}

auto MatrixChatPage::CurrentRoom() const -> Quotient::Room* {
  if (connection_ == nullptr || selected_room_id_.isEmpty()) {
    return nullptr;
  }
  return connection_->room(selected_room_id_);
}

void MatrixChatPage::OnRoomSelected() {
  QListWidgetItem* item = room_list_->currentItem();
  if (item == nullptr) {
    selected_room_id_.clear();
    for (const auto& room_connection : room_connections_) {
      QObject::disconnect(room_connection);
    }
    room_connections_.clear();
    message_edit_->setPlaceholderText(QStringLiteral("Select a chat to start messaging"));
    UpdateComposerState();
    RenderCurrentRoom();
    return;
  }

  const QString room_id = item->data(Qt::UserRole).toString();
  if (room_id != selected_room_id_) {
    selected_room_id_ = room_id;
    for (const auto& room_connection : room_connections_) {
      QObject::disconnect(room_connection);
    }
    room_connections_.clear();
    Quotient::Room* room = connection_ == nullptr ? nullptr : connection_->room(room_id);
    if (room != nullptr) {
      room_connections_.append(connect(
          room, &Quotient::Room::changed, this,
          [this](Quotient::Room::Changes) { RenderCurrentRoom(); }, Qt::QueuedConnection));
      room_connections_.append(connect(
          room, &Quotient::Room::pendingEventAdded, this,
          [this](const Quotient::RoomEvent*) { RenderCurrentRoom(); }, Qt::QueuedConnection));
      room_connections_.append(connect(
          room, &Quotient::Room::pendingEventMerged, this, [this]() { RenderCurrentRoom(); },
          Qt::QueuedConnection));
    }
  }
  Quotient::Room* room = CurrentRoom();
  message_edit_->setPlaceholderText(
      room != nullptr ? QStringLiteral("Message %1")
                            .arg(room->displayName().isEmpty() ? room->id() : room->displayName())
                      : QStringLiteral("Select a chat to start messaging"));
  UpdateComposerState();
  RenderCurrentRoom();
}

void MatrixChatPage::UpdateRoomHeader() {
  if (room_title_label_ == nullptr || room_meta_label_ == nullptr) {
    return;
  }
  Quotient::Room* room = CurrentRoom();
  if (room == nullptr) {
    room_title_label_->setText(QStringLiteral("Select a chat"));
    room_meta_label_->clear();
    return;
  }
  room_title_label_->setText(room->displayName().isEmpty() ? room->id() : room->displayName());
  QString meta;
  if (room->isDirectChat()) {
    meta = QStringLiteral("Direct message");
  } else {
    const int member_count = static_cast<int>(room->joinedMembers().size());
    meta = QStringLiteral("%1 member%2")
               .arg(member_count)
               .arg(member_count == 1 ? QString() : QStringLiteral("s"));
  }
  const QString topic = room->topic().trimmed();
  if (!topic.isEmpty()) {
    if (!meta.isEmpty()) {
      meta += QStringLiteral(" · ");
    }
    meta += topic;
  }
  room_meta_label_->setText(meta);
}

void MatrixChatPage::UpdateAccountLabel() {
  if (account_label_ == nullptr) {
    return;
  }
  account_label_->setText(
      connection_ != nullptr && connection_->isLoggedIn() ? connection_->userId() : QString());
}

void MatrixChatPage::UpdateComposerState() {
  if (message_edit_ == nullptr || send_button_ == nullptr) {
    return;
  }
  const bool has_room = CurrentRoom() != nullptr;
  message_edit_->setEnabled(has_room);
  if (!has_room) {
    message_edit_->setPlaceholderText(QStringLiteral("Select a chat to start messaging"));
  }
  const bool has_text = !message_edit_->toPlainText().trimmed().isEmpty();
  send_button_->setEnabled(has_room && has_text);
}

void MatrixChatPage::ClearMessageList() {
  if (message_layout_ == nullptr) {
    return;
  }
  while (QLayoutItem* item = message_layout_->takeAt(0)) {
    if (QWidget* widget = item->widget()) {
      widget->deleteLater();
    }
    delete item;
  }
}

void MatrixChatPage::RenderConversationPlaceholder(const QString& message) {
  if (message_layout_ == nullptr || message_container_ == nullptr) {
    return;
  }
  ClearMessageList();
  auto* label = new QLabel(message, message_container_);
  label->setAlignment(Qt::AlignCenter);
  label->setWordWrap(true);
  label->setStyleSheet(
      QStringLiteral("background: transparent; color: %1;")
          .arg(CssColor(SecondaryColor(AppTheme().palette.color(QPalette::WindowText)))));
  message_layout_->addStretch(1);
  message_layout_->addWidget(label);
  message_layout_->addStretch(1);
}

void MatrixChatPage::ScrollToLatestMessage() {
  if (message_scroll_ == nullptr) {
    return;
  }
  const auto scroll_to_end = [this]() {
    if (message_scroll_ != nullptr) {
      auto* bar = message_scroll_->verticalScrollBar();
      bar->setValue(bar->maximum());
    }
  };
  QTimer::singleShot(0, this, scroll_to_end);
  // Layout (especially the multiline composer and wrapping bubbles) can settle a frame later.
  QTimer::singleShot(100, this, scroll_to_end);
}

void MatrixChatPage::RenderCurrentRoom() {
  Quotient::Room* room = CurrentRoom();
  UpdateRoomHeader();
  if (room == nullptr) {
    RenderConversationPlaceholder(QStringLiteral("Select a chat on the left to start chatting."));
    return;
  }

  ClearMessageList();
  const QColor text = AppTheme().palette.color(QPalette::WindowText);
  const QString own_user_id = connection_ != nullptr ? connection_->userId() : QString();

  bool have_previous = false;
  QString previous_sender;
  QDateTime previous_timestamp;
  QDate previous_date;
  bool added_any = false;

  const auto append_message = [&](const Quotient::RoomMessageEvent* message, bool pending,
                                  bool failed) {
    if (message == nullptr) {
      return;
    }
    const QString sender_id = message->senderId();
    QString author = room->member(sender_id).displayName();
    if (author.isEmpty()) {
      author = sender_id;
    }
    const bool own = !own_user_id.isEmpty() && sender_id == own_user_id;
    const QDateTime timestamp = message->originTimestamp();
    QDate date = timestamp.toLocalTime().date();
    if (!date.isValid()) {
      date = previous_date.isValid() ? previous_date : QDate::currentDate();
    }

    if (!previous_date.isValid() || date != previous_date) {
      message_layout_->addWidget(CreateDateSeparator(date, text, message_container_));
      previous_date = date;
      have_previous = false;
      previous_sender.clear();
      previous_timestamp = {};
    }

    const bool same_group =
        have_previous && sender_id == previous_sender && previous_timestamp.isValid() &&
        timestamp.isValid() && previous_timestamp.toLocalTime().date() == date &&
        previous_timestamp.secsTo(timestamp) >= 0 && previous_timestamp.secsTo(timestamp) <= 300;

    MessagePresentation presentation;
    presentation.author = author;
    presentation.body = MessageBodyFor(message);
    presentation.initials = InitialsFor(author);
    presentation.avatar_color = AvatarColor(sender_id);
    presentation.own = own;
    presentation.show_header = !same_group;
    presentation.pending = pending;
    presentation.failed = failed;
    QString meta = FormatMessageTimestamp(timestamp);
    if (pending) {
      if (!meta.isEmpty()) {
        meta += QStringLiteral(" · ");
      }
      meta += failed ? QStringLiteral("Failed") : QStringLiteral("Sending…");
    }
    presentation.meta = meta;
    message_layout_->addWidget(CreateMessageWidget(presentation, text, message_container_));
    added_any = true;
    previous_sender = sender_id;
    previous_timestamp = timestamp;
    have_previous = true;
  };

  for (const auto& item : room->messageEvents()) {
    append_message(Quotient::eventCast<const Quotient::RoomMessageEvent>(item.event()), false,
                   false);
  }
  for (const auto& item : room->pendingEvents()) {
    const bool failed = item.deliveryStatus() == Quotient::EventStatus::SendingFailed;
    append_message(Quotient::eventCast<const Quotient::RoomMessageEvent>(item.event()), true,
                   failed);
  }

  if (!added_any) {
    RenderConversationPlaceholder(QStringLiteral("No messages yet. Say hello."));
    return;
  }
  message_layout_->addStretch(1);
  ScrollToLatestMessage();
}

void MatrixChatPage::SendMessage() {
  Quotient::Room* room = CurrentRoom();
  const QString text = message_edit_->toPlainText().trimmed();
  if (room == nullptr || text.isEmpty()) {
    return;
  }
  room->postText(text);
  message_edit_->clear();
  UpdateComposerState();
  message_edit_->setFocus();
}

}  // namespace cppwiki::gui
