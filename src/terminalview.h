// SPDX-License-Identifier: GPL-2.0-or-later
//
// TerminalView - the QML item the plasmoid actually instantiates.
//
// It is a thin subclass of the vendored Konsole::TerminalDisplay that adds
// everything the base class does not expose to QML: right/middle mouse
// buttons, click-to-focus, copy-on-select, built-in clipboard shortcuts,
// Ctrl+wheel zoom, links, a read-only mode, drag-and-drop of file paths, and a
// handful of Q_INVOKABLEs for the widget's context menu.

#pragma once

#include <QQmlEngine>

#include "HistorySearch.h"
#include "Links.h"
#include "TerminalDisplay.h"

#include <optional>

class TerminalView : public Konsole::TerminalDisplay
{
    Q_OBJECT
    QML_NAMED_ELEMENT(TerminalView)

    /** Paste the primary selection on middle click. Off by default. */
    Q_PROPERTY(bool middleClickPaste READ middleClickPaste WRITE setMiddleClickPaste NOTIFY middleClickPasteChanged)
    /**
     * Emit multilinePasteRequested(text) instead of pasting or dropping text
     * with a line break, unless the program has switched on bracketed paste;
     * pasteText() then pastes it. Off by default.
     */
    Q_PROPERTY(bool confirmMultilinePaste READ confirmMultilinePaste WRITE setConfirmMultilinePasteQml NOTIFY confirmMultilinePasteChanged)
    /** Copy to the clipboard as soon as a selection is made with the mouse. */
    Q_PROPERTY(bool copyOnSelect READ copyOnSelect WRITE setCopyOnSelect NOTIFY copyOnSelectChanged)
    /**
     * Send nothing to the program: no keys, pasted or dropped text, mouse
     * clicks or wheel turns. Selecting, copying, scrolling and zooming work.
     */
    Q_PROPERTY(bool readOnly READ readOnly WRITE setReadOnly NOTIFY readOnlyChanged)
    /** Handle Ctrl+Shift+C/V/F/+/-/0, Ctrl+Insert and Shift+Insert inside the view. */
    Q_PROPERTY(bool builtInShortcuts READ builtInShortcuts WRITE setBuiltInShortcuts NOTIFY builtInShortcutsChanged)
    /** Emit zoomRequested() on Ctrl+wheel instead of scrolling. */
    Q_PROPERTY(bool wheelZoom READ wheelZoom WRITE setWheelZoom NOTIFY wheelZoomChanged)
    /** Give the view keyboard focus when it is clicked. */
    Q_PROPERTY(bool focusOnClick READ focusOnClick WRITE setFocusOnClick NOTIFY focusOnClickChanged)
    /** Padding between the widget edge and the character grid, in pixels. */
    Q_PROPERTY(int padding READ padding WRITE setPadding NOTIFY paddingChanged)
    /** 0 = block, 1 = underline, 2 = I-beam. */
    Q_PROPERTY(int cursorShape READ cursorShape WRITE setCursorShape NOTIFY cursorShapeChanged)
    /** 0 = system beep, 1 = notification, 2 = visual, 3 = none. */
    Q_PROPERTY(int bellMode READ bellModeInt WRITE setBellModeInt NOTIFY bellModeChanged)
    /** True while the mouse has selected some text. */
    Q_PROPERTY(bool hasSelection READ hasSelection NOTIFY selectionChangedNotify)
    /** Characters treated as part of a word for double-click selection. */
    Q_PROPERTY(QString wordCharacters READ wordCharactersQml WRITE setWordCharactersQml NOTIFY wordCharactersChanged)

public:
    explicit TerminalView(QQuickItem *parent = nullptr);
    ~TerminalView() override;

    bool middleClickPaste() const;
    void setMiddleClickPaste(bool enabled);

    void setConfirmMultilinePasteQml(bool enabled);

    bool copyOnSelect() const;
    void setCopyOnSelect(bool enabled);

    bool readOnly() const;
    void setReadOnly(bool readOnly);

    bool builtInShortcuts() const;
    void setBuiltInShortcuts(bool enabled);

    bool wheelZoom() const;
    void setWheelZoom(bool enabled);

    bool focusOnClick() const;
    void setFocusOnClick(bool enabled);

    int padding() const;
    void setPadding(int padding);

    int cursorShape() const;
    void setCursorShape(int shape);

    int bellModeInt() const;
    void setBellModeInt(int mode);

    QString wordCharactersQml() const;
    void setWordCharactersQml(const QString &chars);

    bool hasSelection() const;

public Q_SLOTS:
    /** Copy the current selection to the clipboard. */
    void copy();
    /** Paste the clipboard into the terminal. */
    void paste();
    /** Paste the primary selection into the terminal. */
    void pastePrimary();
    /** Paste @p text without asking, whatever confirmMultilinePaste says. */
    void pasteText(const QString &text);
    /** Drop the current selection. */
    void clearSelection();
    /** Return the selected text, or an empty string. */
    QString selectedText() const;
    /** Scroll the view to the bottom. */
    void scrollToBottom();
    /** Scroll by @p lines (negative scrolls up). */
    void scrollLines(int lines);
    /** Scroll by @p pages (negative scrolls up). */
    void scrollPages(int pages);
    /** Scroll so that scrollback line @p line is at the top of the view. */
    void scrollToLine(int line);
    /** First scrollback line currently visible. */
    int currentScrollLine() const;
    /**
     * Search the scrollback for @p text as it is, in portions, so that a long
     * one does not block Plasma; findFinished() has the result, maybe before
     * this returns. A match is selected and scrolled to, and the view then
     * stays there when there is new output.
     *
     * @p direction is -1 for the match above the selected one, 1 for the one
     * below it, and 0, while the text is typed, for the last one in the view.
     * Text that is not found there is searched further up. All of them go on
     * at the other end. An empty text only removes the selection.
     *
     * @p coveredHeight is the height of what covers the top of the view, in
     * pixels.
     */
    void find(const QString &text, int direction, bool matchCase, qreal coveredHeight = 0);
    /** Give up a search that is still going on, and follow new output again if the end is in view. */
    void endFind();
    /**
     * The http, https or mailto address shown at @p position (item
     * coordinates), or an empty string.
     */
    QString linkAt(const QPointF &position) const;
    /** Copy @p text to the clipboard. */
    void copyText(const QString &text);
    /** Feed a key press to the emulation, e.g. from a toolbar button. */
    void sendKey(int key, int modifiers = 0, const QString &text = QString());

Q_SIGNALS:
    void middleClickPasteChanged();
    void confirmMultilinePasteChanged();
    void copyOnSelectChanged();
    void readOnlyChanged();
    void builtInShortcutsChanged();
    void wheelZoomChanged();
    void focusOnClickChanged();
    void paddingChanged();
    void cursorShapeChanged();
    void bellModeChanged();
    void wordCharactersChanged();
    /** There is a selection now, or none any more, as after new output. */
    void selectionChangedNotify();
    /** The user asked for a context menu at @p position (item coordinates). */
    void contextMenuRequested(const QPointF &position);
    /** Ctrl+wheel or Ctrl+Shift+/- ; @p delta is in points. */
    void zoomRequested(int delta);
    /** Ctrl+Shift+0 */
    void zoomResetRequested();
    /** Ctrl+Shift+F. The program gets this key if nothing is connected. */
    void findRequested();
    /**
     * The search has ended. @p covered is true if the match is under the
     * covered height, because there is nothing above it to scroll to.
     */
    void findFinished(bool found, bool covered);
    /**
     * Ctrl+click on a link, or Ctrl+Shift+click where the program uses the
     * mouse. Links react to these keys only if something is connected.
     */
    void linkActivated(const QString &address);
    /**
     * Not emitted since 1.2.0, when the view began to paste what is dropped on
     * it. The widget package still handles it for engines before that.
     */
    void textDropped(const QString &text);

private:
    void applyScrollChange();
    void showMatch(QPoint first, QPoint last);
    bool handleShortcut(const QKeyEvent *event);
    void scrollWithKey(const QKeyEvent *event);
    bool opensLinks(Qt::KeyboardModifiers modifiers) const;
    Konsole::Link linkUnder(const QPointF &position) const;
    void pointerMoved(const QHoverEvent *event);
    void modifierKeyEvent(const QKeyEvent *event);
    void updateLink();

protected:
    bool acceptsInput() const override;
    void connectNotify(const QMetaMethod &signal) override;
    void imageUpdated() override;
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;
    void hoverEnterEvent(QHoverEvent *event) override;
    void hoverMoveEvent(QHoverEvent *event) override;
    void hoverLeaveEvent(QHoverEvent *event) override;
    void inputMethodEvent(QInputMethodEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseUngrabEvent() override;
    void wheelEvent(QWheelEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    bool m_middleClickPaste = false;
    bool m_copyOnSelect = false;
    bool m_readOnly = false;
    bool m_builtInShortcuts = true;
    bool m_wheelZoom = true;
    bool m_focusOnClick = true;
    int m_cursorShape = 0;
    int m_bellMode = 3;
    int m_wheelZoomDelta = 0;
    HistorySearch m_search;
    qreal m_coveredHeight = 0;
    // Links are looked for only while these keys are held and the pointer is
    // over the view.
    std::optional<QPointF> m_pointer;
    Qt::KeyboardModifiers m_modifiers;
    Konsole::Link m_link; // the one that is underlined
    // Where a click that opens a link was pressed, until it is released or
    // turns out to be a drag.
    std::optional<QPointF> m_linkPress;
    QString m_pressedAddress;
    QString m_openedAddress;
    quint64 m_openedAt = 0;
    QString m_wordCharacters = QStringLiteral(":@-./_~?&=%+#");
};
