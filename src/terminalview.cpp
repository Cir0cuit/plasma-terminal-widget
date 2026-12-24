// SPDX-License-Identifier: GPL-2.0-or-later

#include "terminalview.h"

#include "Screen.h"
#include "ScreenWindow.h"
#include "TerminalSession.h"

#include <QClipboard>
#include <QDragEnterEvent>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMetaMethod>
#include <QMimeData>
#include <QStyleHints>
#include <QUrl>
#include <QWheelEvent>
#include <QtMath>

#include <limits>

using namespace Konsole;

TerminalView::TerminalView(QQuickItem *parent)
    : TerminalDisplay(parent)
{
    // The base class only accepts the left button, which leaves no way to
    // offer a context menu or a middle-click paste.
    setAcceptedMouseButtons(Qt::LeftButton | Qt::RightButton | Qt::MiddleButton);
    setFlag(ItemAcceptsDrops, true);
    setCursor(Qt::IBeamCursor);

    setBellMode(m_bellMode);
    setWordCharacters(m_wordCharacters);

    // A plain drag always selects; Ctrl drags the selected text out.
    setCtrlDrag(true);

    connect(this, &TerminalDisplay::copyAvailable, this, &TerminalView::selectionChangedNotify);
    connect(this, &TerminalDisplay::textSelected, this, [this](const QString &text) {
        if (m_copyOnSelect) {
            QGuiApplication::clipboard()->setText(text);
        }
    });

    connect(this, &TerminalDisplay::usesMouseChanged, this, &TerminalView::updateLink);

    connect(&m_search, &HistorySearch::matchFound, this, &TerminalView::showMatch);
    connect(&m_search, &HistorySearch::noMatchFound, this, [this] {
        clearSelection();
        Q_EMIT findFinished(false, false);
    });
}

TerminalView::~TerminalView() = default;

bool TerminalView::middleClickPaste() const
{
    return m_middleClickPaste;
}

void TerminalView::setMiddleClickPaste(bool enabled)
{
    if (m_middleClickPaste == enabled) {
        return;
    }
    m_middleClickPaste = enabled;
    Q_EMIT middleClickPasteChanged();
}

void TerminalView::setConfirmMultilinePasteQml(bool enabled)
{
    if (confirmMultilinePaste() == enabled) {
        return;
    }
    setConfirmMultilinePaste(enabled);
    Q_EMIT confirmMultilinePasteChanged();
}

bool TerminalView::copyOnSelect() const
{
    return m_copyOnSelect;
}

void TerminalView::setCopyOnSelect(bool enabled)
{
    if (m_copyOnSelect == enabled) {
        return;
    }
    m_copyOnSelect = enabled;
    Q_EMIT copyOnSelectChanged();
}

bool TerminalView::readOnly() const
{
    return m_readOnly;
}

void TerminalView::setReadOnly(bool readOnly)
{
    if (m_readOnly == readOnly) {
        return;
    }
    m_readOnly = readOnly;
    acceptsInputChanged();
    updateLink();
    Q_EMIT readOnlyChanged();
}

bool TerminalView::acceptsInput() const
{
    return !m_readOnly;
}

bool TerminalView::builtInShortcuts() const
{
    return m_builtInShortcuts;
}

void TerminalView::setBuiltInShortcuts(bool enabled)
{
    if (m_builtInShortcuts == enabled) {
        return;
    }
    m_builtInShortcuts = enabled;
    Q_EMIT builtInShortcutsChanged();
}

bool TerminalView::wheelZoom() const
{
    return m_wheelZoom;
}

void TerminalView::setWheelZoom(bool enabled)
{
    if (m_wheelZoom == enabled) {
        return;
    }
    m_wheelZoom = enabled;
    Q_EMIT wheelZoomChanged();
}

bool TerminalView::focusOnClick() const
{
    return m_focusOnClick;
}

void TerminalView::setFocusOnClick(bool enabled)
{
    if (m_focusOnClick == enabled) {
        return;
    }
    m_focusOnClick = enabled;
    Q_EMIT focusOnClickChanged();
}

int TerminalView::padding() const
{
    return margin();
}

void TerminalView::setPadding(int padding)
{
    if (margin() == padding) {
        return;
    }
    setMargin(padding);
    setVTFont(getVTFont()); // recompute the character grid now, as setLineSpacing() does
    Q_EMIT paddingChanged();
}

int TerminalView::cursorShape() const
{
    return m_cursorShape;
}

void TerminalView::setCursorShape(int shape)
{
    if (m_cursorShape == shape) {
        return;
    }
    m_cursorShape = qBound(0, shape, 2);
    setKeyboardCursorShape(static_cast<Emulation::KeyboardCursorShape>(m_cursorShape));
    QQuickPaintedItem::update();
    Q_EMIT cursorShapeChanged();
}

int TerminalView::bellModeInt() const
{
    return m_bellMode;
}

void TerminalView::setBellModeInt(int mode)
{
    if (m_bellMode == mode) {
        return;
    }
    m_bellMode = qBound(0, mode, 3);
    setBellMode(m_bellMode);
    Q_EMIT bellModeChanged();
}

QString TerminalView::wordCharactersQml() const
{
    return m_wordCharacters;
}

void TerminalView::setWordCharactersQml(const QString &chars)
{
    if (m_wordCharacters == chars) {
        return;
    }
    m_wordCharacters = chars;
    setWordCharacters(chars);
    Q_EMIT wordCharactersChanged();
}

bool TerminalView::hasSelection() const
{
    return screenWindow() && screenWindow()->screen()->hasSelection();
}

void TerminalView::copy()
{
    copyClipboard();
}

void TerminalView::paste()
{
    if (m_readOnly) {
        return;
    }
    pasteClipboard();
}

void TerminalView::pastePrimary()
{
    if (m_readOnly) {
        return;
    }
    pasteSelection();
}

void TerminalView::pasteText(const QString &text)
{
    if (m_readOnly) {
        return;
    }
    sendPaste(text);
}

void TerminalView::clearSelection()
{
    if (screenWindow()) {
        screenWindow()->clearSelection();
    }
}

QString TerminalView::selectedText() const
{
    return screenWindow() ? screenWindow()->selectedText(true) : QString();
}

void TerminalView::scrollToBottom()
{
    scrollToEnd();
}

// Scrolling from QML has to do what the internal scrollbar does: move the
// window, decide whether new output should still stick to the bottom, and ask
// the display to rebuild its image. Without the trackOutput update the view
// snaps straight back to the end.
void TerminalView::applyScrollChange()
{
    auto *window = screenWindow();
    if (!window) {
        return;
    }

    const int lastLine = qMax(0, window->lineCount() - window->windowLines());
    window->setTrackOutput(window->currentLine() >= lastLine);

    updateImage();
    QQuickPaintedItem::update();
}

void TerminalView::scrollLines(int lines)
{
    if (screenWindow()) {
        screenWindow()->scrollBy(ScreenWindow::ScrollLines, lines);
        applyScrollChange();
    }
}

void TerminalView::scrollPages(int pages)
{
    if (screenWindow()) {
        screenWindow()->scrollBy(ScreenWindow::ScrollPages, pages);
        applyScrollChange();
    }
}

void TerminalView::scrollToLine(int line)
{
    if (screenWindow()) {
        screenWindow()->scrollTo(line);
        applyScrollChange();
    }
}

int TerminalView::currentScrollLine() const
{
    return screenWindow() ? screenWindow()->currentLine() : 0;
}

void TerminalView::find(const QString &text, int direction, bool matchCase, qreal coveredHeight)
{
    if (text.isEmpty()) {
        m_search.cancel();
        clearSelection();
        return;
    }
    m_coveredHeight = coveredHeight;
    m_search.start(screenWindow(),
                   text,
                   matchCase ? Qt::CaseSensitive : Qt::CaseInsensitive,
                   direction < 0       ? HistorySearch::Up
                       : direction > 0 ? HistorySearch::Down
                                       : HistorySearch::FromWindow);
}

void TerminalView::endFind()
{
    m_search.cancel();
    if (screenWindow()) {
        screenWindow()->setTrackOutput(screenWindow()->atEndOfOutput());
    }
}

void TerminalView::showMatch(QPoint first, QPoint last)
{
    ScreenWindow *window = screenWindow();
    // The window learns about new output a moment later. If that has dropped
    // lines, it would move away from the match.
    window->notifyOutputChanged();
    window->screen()->resetScrolledLines();
    window->screen()->resetDroppedLines();

    const int lines = window->windowLines();
    const int lineHeight = qMax(1, getFontMetrics().height());
    const int covered = qBound(0, qCeil((m_coveredHeight - margin()) / lineHeight), lines - 1);

    if (first.y() < window->currentLine() + covered || last.y() >= window->currentLine() + lines) {
        // to the middle of what is not covered
        window->scrollTo(first.y() - covered - (lines - covered) / 2);
    }
    applyScrollChange();
    // The match stays in view while the program goes on.
    window->setTrackOutput(false);

    // The engine counts cells in an int, which ends after some ten million lines.
    const int top = window->currentLine();
    if (last.y() < std::numeric_limits<int>::max() / window->windowColumns()) {
        window->setSelectionStart(first.x(), first.y() - top, false);
        window->setSelectionEnd(last.x(), last.y() - top);
    }
    Q_EMIT findFinished(true, first.y() - top < covered);
}

QString TerminalView::linkAt(const QPointF &position) const
{
    return linkUnder(position).address;
}

void TerminalView::copyText(const QString &text)
{
    QGuiApplication::clipboard()->setText(text);
}

Link TerminalView::linkUnder(const QPointF &position) const
{
    const auto [column, line] = getCharacterPosition(position);
    if (column < 0 || line < 0 || !QRectF(imageToWidget(QRect(column, line, 1, 1))).contains(position)) {
        return {}; // beside the text
    }
    return Konsole::linkAt(
        [this](int number, std::vector<Character> &cells) {
            return readShownLine(number, cells);
        },
        QPoint(column, line));
}

// Whether a click with these keys opens a link. A program that uses the mouse
// gets the click unless Shift is held. (Konsole passes it on as well, but
// opens the link with it at the same time.)
bool TerminalView::opensLinks(Qt::KeyboardModifiers modifiers) const
{
    return (modifiers & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) == Qt::ControlModifier && !isForProgram(modifiers)
        && isSignalConnected(QMetaMethod::fromSignal(&TerminalView::linkActivated));
}

// With hover events the items behind this one get none, on which the widget
// package of an earlier version relies.
void TerminalView::connectNotify(const QMetaMethod &signal)
{
    if (signal == QMetaMethod::fromSignal(&TerminalView::linkActivated)) {
        setAcceptHoverEvents(true);
    }
    TerminalDisplay::connectNotify(signal);
}

void TerminalView::updateLink()
{
    const Link link = m_pointer && opensLinks(m_modifiers) ? linkUnder(*m_pointer) : Link();
    if (link == m_link) {
        return;
    }
    m_link = link;
    if (link.isEmpty()) {
        unmarkLink();
    } else {
        markLink(link.first, link.last);
    }
}

// Called for all output, so this must cost nothing while no key is held.
void TerminalView::imageUpdated()
{
    if (m_modifiers.testFlag(Qt::ControlModifier)) {
        updateLink();
    }
}

void TerminalView::pointerMoved(const QHoverEvent *event)
{
    // Qt Quick repeats this event when it draws a frame, with the keys as they
    // were at the last input: without a modifier that has just been pressed.
    if (m_pointer != event->position()) {
        m_pointer = event->position();
        m_modifiers = event->modifiers();
    }
    updateLink();
}

void TerminalView::hoverEnterEvent(QHoverEvent *event)
{
    pointerMoved(event);
    TerminalDisplay::hoverEnterEvent(event);
}

void TerminalView::hoverMoveEvent(QHoverEvent *event)
{
    pointerMoved(event);
    TerminalDisplay::hoverMoveEvent(event);
}

void TerminalView::hoverLeaveEvent(QHoverEvent *event)
{
    m_pointer.reset();
    updateLink();
    TerminalDisplay::hoverLeaveEvent(event);
}

// The event of a modifier key has the modifiers from before it.
void TerminalView::modifierKeyEvent(const QKeyEvent *event)
{
    Qt::KeyboardModifiers modifiers = event->modifiers();
    Qt::KeyboardModifier changed = Qt::NoModifier;
    switch (event->key()) {
    case Qt::Key_Control:
        changed = Qt::ControlModifier;
        break;
    case Qt::Key_Shift:
        changed = Qt::ShiftModifier;
        break;
    case Qt::Key_Alt:
        changed = Qt::AltModifier;
        break;
    case Qt::Key_Meta:
        changed = Qt::MetaModifier;
        break;
    default:
        break;
    }
    if (changed != Qt::NoModifier) {
        modifiers.setFlag(changed, event->type() == QEvent::KeyPress);
    }
    if (modifiers != m_modifiers) {
        m_modifiers = modifiers;
        updateLink();
    }
}

void TerminalView::keyReleaseEvent(QKeyEvent *event)
{
    modifierKeyEvent(event);
    TerminalDisplay::keyReleaseEvent(event);
}

void TerminalView::focusOutEvent(QFocusEvent *event)
{
    // The release of a key goes to whatever has the focus now.
    m_modifiers = Qt::NoModifier;
    updateLink();
    TerminalDisplay::focusOutEvent(event);
}

void TerminalView::sendKey(int key, int modifiers, const QString &text)
{
    if (m_readOnly) {
        return;
    }
    simulateKeyPress(key, modifiers, true, 0, text);
}

void TerminalView::inputMethodEvent(QInputMethodEvent *event)
{
    // Read-only covers text from input methods too, not only key presses.
    if (m_readOnly) {
        event->accept();
        return;
    }
    TerminalDisplay::inputMethodEvent(event);
}

// The keys the view handles itself, also in read-only mode. None of them
// reaches the program.
bool TerminalView::handleShortcut(const QKeyEvent *event)
{
    const auto mods = event->modifiers();
    if (event->key() == Qt::Key_Insert) {
        const auto keys = mods & ~Qt::KeypadModifier;
        if (keys == Qt::ShiftModifier) {
            paste();
            return true;
        }
        if (keys == Qt::ControlModifier) {
            copy();
            return true;
        }
    }
    if (!mods.testFlag(Qt::ControlModifier) || !mods.testFlag(Qt::ShiftModifier)) {
        return false;
    }

    // Shift turns the keys labelled 0 and + into other characters on many
    // keyboards. Qt does not tell the label, only the place of a key.
    constexpr quint32 zeroKey = 19; // XKB key codes, on X11 and Wayland
    constexpr quint32 rightOfZeroKey = 20; // + on Nordic and Portuguese keyboards
    constexpr quint32 secondRightOfPKey = 35; // + on German, Spanish and Italian keyboards
    const quint32 place = event->nativeScanCode();
    int key = event->key();
    if (key == Qt::Key_Equal && place == zeroKey) {
        key = Qt::Key_0;
    } else if ((key == Qt::Key_Asterisk && (place == secondRightOfPKey || place == rightOfZeroKey)) || (key == Qt::Key_Question && place == rightOfZeroKey)) {
        key = Qt::Key_Plus;
    }

    switch (key) {
    case Qt::Key_C:
        copy();
        return true;
    case Qt::Key_V:
        paste();
        return true;
    case Qt::Key_F:
        // The widget package of an earlier version has no search.
        if (!isSignalConnected(QMetaMethod::fromSignal(&TerminalView::findRequested))) {
            return false;
        }
        Q_EMIT findRequested();
        return true;
    case Qt::Key_Plus:
    case Qt::Key_Equal:
        Q_EMIT zoomRequested(1);
        return true;
    case Qt::Key_Minus:
    case Qt::Key_Underscore:
        Q_EMIT zoomRequested(-1);
        return true;
    case Qt::Key_0:
    case Qt::Key_ParenRight:
        Q_EMIT zoomResetRequested();
        return true;
    default:
        return false;
    }
}

// Outside of read-only mode the emulation does this, with its key table.
void TerminalView::scrollWithKey(const QKeyEvent *event)
{
    if (!screenWindow() || (event->modifiers() & ~Qt::KeypadModifier) != Qt::ShiftModifier) {
        return;
    }

    switch (event->key()) {
    case Qt::Key_Up:
        screenWindow()->handleCommandFromKeyboard(KeyboardTranslator::ScrollLineUpCommand);
        break;
    case Qt::Key_Down:
        screenWindow()->handleCommandFromKeyboard(KeyboardTranslator::ScrollLineDownCommand);
        break;
    case Qt::Key_PageUp:
        screenWindow()->handleCommandFromKeyboard(KeyboardTranslator::ScrollPageUpCommand);
        break;
    case Qt::Key_PageDown:
        screenWindow()->handleCommandFromKeyboard(KeyboardTranslator::ScrollPageDownCommand);
        break;
    case Qt::Key_Home:
        screenWindow()->handleCommandFromKeyboard(KeyboardTranslator::ScrollUpToTopCommand);
        break;
    case Qt::Key_End:
        screenWindow()->handleCommandFromKeyboard(KeyboardTranslator::ScrollDownToBottomCommand);
        break;
    default:
        break;
    }
}

void TerminalView::keyPressEvent(QKeyEvent *event)
{
    modifierKeyEvent(event);

    if (m_builtInShortcuts && handleShortcut(event)) {
        event->accept();
        return;
    }

    if (m_readOnly) {
        scrollWithKey(event);
        event->accept();
        return;
    }

    TerminalDisplay::keyPressEvent(event);
}

void TerminalView::mousePressEvent(QMouseEvent *event)
{
    if (m_focusOnClick) {
        forceActiveFocus();
    }

    m_linkPress.reset();
    if (event->button() == Qt::LeftButton && opensLinks(event->modifiers())) {
        const QString address = linkUnder(event->position()).address;
        // A double click opens it once.
        const quint64 interval = QGuiApplication::styleHints()->mouseDoubleClickInterval();
        const bool isRepeated = address == m_openedAddress && event->timestamp() < m_openedAt + interval;
        if (!address.isEmpty() && !isRepeated) {
            m_linkPress = event->position();
            m_pressedAddress = address;
        }
    }

    // A program that uses the mouse gets every button, unless Shift is held.
    if (isForProgram(event->modifiers())) {
        TerminalDisplay::mousePressEvent(event);
        return;
    }

    if (event->button() == Qt::RightButton) {
        Q_EMIT contextMenuRequested(event->position());
        event->accept();
        return;
    }

    if (event->button() == Qt::MiddleButton) {
        if (m_middleClickPaste && !m_readOnly) {
            pasteSelection();
        }
        event->accept();
        return;
    }

    TerminalDisplay::mousePressEvent(event);
}

void TerminalView::mouseMoveEvent(QMouseEvent *event)
{
    if (m_linkPress) {
        const QPointF moved = event->position() - *m_linkPress;
        const int distance = QGuiApplication::styleHints()->startDragDistance();
        if (qAbs(moved.x()) <= distance && qAbs(moved.y()) <= distance) {
            event->accept();
            return; // still a click
        }
        m_linkPress.reset();
        m_pointer.reset();
        updateLink();
    }
    TerminalDisplay::mouseMoveEvent(event);
}

void TerminalView::mouseReleaseEvent(QMouseEvent *event)
{
    const bool isLinkClick = m_linkPress && event->button() == Qt::LeftButton;
    if (isLinkClick) {
        m_linkPress.reset();
    }
    TerminalDisplay::mouseReleaseEvent(event);

    // Output can have moved the text in between.
    if (isLinkClick && opensLinks(event->modifiers()) && linkUnder(event->position()).address == m_pressedAddress) {
        m_openedAddress = m_pressedAddress;
        m_openedAt = event->timestamp();
        Q_EMIT linkActivated(m_openedAddress);
    }
}

void TerminalView::mouseUngrabEvent()
{
    m_linkPress.reset();
    TerminalDisplay::mouseUngrabEvent();
}

void TerminalView::wheelEvent(QWheelEvent *event)
{
    if (m_wheelZoom && event->modifiers().testFlag(Qt::ControlModifier)) {
        // One step per wheel notch (120), however finely the device slices it.
        m_wheelZoomDelta += event->angleDelta().y();
        while (qAbs(m_wheelZoomDelta) >= 120) {
            const int step = m_wheelZoomDelta > 0 ? 1 : -1;
            m_wheelZoomDelta -= step * 120;
            Q_EMIT zoomRequested(step);
        }
        event->accept();
        return;
    }

    TerminalDisplay::wheelEvent(event);
}

void TerminalView::dragEnterEvent(QDragEnterEvent *event)
{
    if (m_readOnly) {
        event->ignore();
        return;
    }

    if (event->mimeData()->hasUrls() || event->mimeData()->hasText()) {
        event->acceptProposedAction();
        return;
    }

    event->ignore();
}

void TerminalView::dropEvent(QDropEvent *event)
{
    if (m_readOnly) {
        event->ignore();
        return;
    }

    const QList<QUrl> urls = event->mimeData()->urls();
    const QString text = urls.isEmpty() ? event->mimeData()->text() : quotedUrls(urls);
    if (text.isEmpty()) {
        event->ignore();
        return;
    }

    event->acceptProposedAction();
    forceActiveFocus();
    // Not through textDropped(): the widget package would send the text as if
    // it was typed, and every line of it would run at once.
    requestPaste(text);
    if (screenWindow()) {
        scrollToEnd();
    }
}
