/*
    SPDX-FileCopyrightText: 2007-2008 Robert Knight <robertknight@gmail.com>
    SPDX-FileCopyrightText: 1997, 1998 Lars Doelle <lars.doelle@on-line.de>
    SPDX-FileCopyrightText: 1996 Matthias Ettrich <ettrich@kde.org>

    SPDX-License-Identifier: GPL-2.0-or-later

    This program is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with this program; if not, write to the Free Software
    Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA
    02110-1301  USA.
*/

// Own
#include "Emulation.h"

// System
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

// Qt
#include <QApplication>
#include <QClipboard>
#include <QHash>
#include <QKeyEvent>
#include <QRegExp>
#include <QTextStream>
#include <QThread>

#include <QTime>

// KDE
// #include <kdebug.h>

// Konsole
#include "KeyboardTranslator.h"
#include "Screen.h"
#include "ScreenWindow.h"
#include "TerminalCharacterDecoder.h"

using namespace Konsole;

Emulation::Emulation()
    : _currentScreen(nullptr)
    , _codec(nullptr)
    , _decoder(nullptr)
    , _keyTranslator(nullptr)
    , _usesMouse(false)
    , _bracketedPasteMode(false)
{
    // create screens with a default size
    _primaryScreen = std::make_unique<Screen>(40, 80);
    _alternateScreen = std::make_unique<Screen>(40, 80);
    _currentScreen = _primaryScreen.get();
    _alternateScreen->setShown(false); // (patched) see setScreen()

    QObject::connect(&_bulkTimer1, &QTimer::timeout, this, &Emulation::showBulk);
    QObject::connect(&_bulkTimer2, &QTimer::timeout, this, &Emulation::showBulk);

    // listen for mouse status changes
    connect(this, &Emulation::programUsesMouseChanged, &Emulation::usesMouseChanged);
    connect(this, &Emulation::programBracketedPasteModeChanged, &Emulation::bracketedPasteModeChanged);

    connect(this, &Emulation::cursorChanged, [this](KeyboardCursorShape cursorShape, bool blinkingCursorEnabled) {
        Q_EMIT titleChanged(50,
                            QString(QLatin1String("CursorShape=%1;BlinkingCursorEnabled=%2")).arg(static_cast<int>(cursorShape)).arg(blinkingCursorEnabled));
    });
}

Emulation::~Emulation() = default;

bool Emulation::programUsesMouse() const
{
    return _usesMouse;
}

void Emulation::usesMouseChanged(bool usesMouse)
{
    _usesMouse = usesMouse;
}

bool Emulation::programBracketedPasteMode() const
{
    return _bracketedPasteMode;
}

// (patched)
bool Emulation::programUsesAlternateScreen() const
{
    return _currentScreen == _alternateScreen.get();
}

void Emulation::bracketedPasteModeChanged(bool bracketedPasteMode)
{
    _bracketedPasteMode = bracketedPasteMode;
}

ScreenWindow *Emulation::createWindow()
{
    auto window = std::make_unique<ScreenWindow>();
    window->setScreen(_currentScreen);

    connect(window.get(), &ScreenWindow::selectionChanged, this, &Emulation::bufferedUpdate);

    connect(this, &Emulation::outputChanged, window.get(), &ScreenWindow::notifyOutputChanged);

    connect(this, &Emulation::handleCommandFromKeyboard, window.get(), &ScreenWindow::handleCommandFromKeyboard);
    connect(this, &Emulation::outputFromKeypressEvent, window.get(), &ScreenWindow::scrollToEnd);

    _windows.push_back(std::move(window));

    return _windows.back().get();
}

void Emulation::setScreen(int n)
{
    Screen *old = _currentScreen;
    Screen *screens[2] = {_primaryScreen.get(), _alternateScreen.get()};
    _currentScreen = screens[n & 1];
    if (_currentScreen != old) {
        // (patched) resizing treats the hidden screen differently
        old->setShown(false);
        _currentScreen->setShown(true);

        // tell all windows onto this emulation to switch to the newly active screen
        for (const auto &window : std::as_const(_windows))
            window->setScreen(_currentScreen);
    }
}

void Emulation::clearHistory()
{
    _primaryScreen->setScroll(_primaryScreen->getScroll(), false);
}
void Emulation::setHistory(const HistoryType &t)
{
    _primaryScreen->setScroll(t);

    showBulk();
}

const HistoryType &Emulation::history() const
{
    return _primaryScreen->getScroll();
}

void Emulation::setCodec(const QTextCodec *qtc)
{
    if (!qtc)
        qtc = QTextCodec::codecForLocale();

    // (patched) the same decoder goes on: a program can reset the terminal in
    // the middle of a read that ends with half a character
    if (!_decoder || _codec != qtc) {
        _decoder = std::unique_ptr<QTextDecoder>(qtc->makeDecoder());
        _incompleteCharacter.clear();
    }
    _codec = qtc;

    Q_EMIT useUtf8Request(utf8());
}

void Emulation::setCodec(EmulationCodec codec)
{
    if (codec == Utf8Codec)
        setCodec(QTextCodec::codecForName("utf8"));
    else if (codec == LocaleCodec)
        setCodec(QTextCodec::codecForLocale());
}

void Emulation::setKeyBindings(const QString &name)
{
    _keyTranslator = KeyboardTranslatorManager::instance()->findTranslator(name);
    if (!_keyTranslator) {
        _keyTranslator = KeyboardTranslatorManager::instance()->defaultTranslator();
    }
}

QString Emulation::keyBindings() const
{
    return _keyTranslator->name();
}

void Emulation::receiveChar(char32_t c)
// process application unicode input to terminal
// this is a trivial scanner
{
    c &= 0xff;
    switch (c) {
    case '\b':
        _currentScreen->backspace();
        break;
    case '\t':
        _currentScreen->tab();
        break;
    case '\n':
        _currentScreen->newLine();
        break;
    case '\r':
        _currentScreen->toStartOfLine();
        break;
    case 0x07:
        Q_EMIT stateSet(NOTIFYBELL);
        break;
    default:
        _currentScreen->displayCharacter(c);
        break;
    };
}

void Emulation::sendKeyEvent(QKeyEvent *ev, bool)
{
    Q_EMIT stateSet(NOTIFYNORMAL);

    if (!ev->text().isEmpty()) { // A block of text
        // Note that the text is proper unicode.
        // We should do a conversion here
        Q_EMIT sendData(ev->text().toUtf8().constData(), ev->text().length());
    }
}

void Emulation::sendString(const char *, int)
{
    // default implementation does nothing
}

void Emulation::sendMouseEvent(int /*buttons*/, int /*column*/, int /*row*/, int /*eventType*/)
{
    // default implementation does nothing
}

/*
   We are doing code conversion from locale to unicode first.
TODO: Character composition from the old code.  See #96536
*/

// (patched) how many bytes at the end are the start of a character
static int incompleteUtf8(QByteArrayView bytes)
{
    for (int count = 1; count <= 3 && count <= bytes.size(); ++count) {
        const uchar byte = bytes[bytes.size() - count];
        if ((byte & 0xc0) == 0x80)
            continue;
        const int length = byte >= 0xf0 ? 4 : byte >= 0xe0 ? 3 : byte >= 0xc0 ? 2 : 1;
        return length > count ? count : 0;
    }
    return 0;
}

void Emulation::receiveData(const char *text, int length)
{
    Q_EMIT stateSet(NOTIFYACTIVITY);

    bufferedUpdate();

    // (patched) The start of a character whose other bytes come with the next
    // read waits here. The decoder would keep it, too, but if something else
    // follows, it drops the first character of that, such as ESC.
    QByteArray bytes = _incompleteCharacter + QByteArray::fromRawData(text, length);
    const int incomplete = utf8() ? incompleteUtf8(bytes) : 0;
    _incompleteCharacter = bytes.last(incomplete);
    bytes.chop(incomplete);
    const QString utf16Text = _decoder->toUnicode(bytes);

    // send characters to terminal emulator
    // (patched) the two halves of a character above U+FFFF together
    for (qsizetype i = 0; i < utf16Text.size(); ++i) {
        const QChar c = utf16Text.at(i);
        if (c.isHighSurrogate() && i + 1 < utf16Text.size() && utf16Text.at(i + 1).isLowSurrogate())
            receiveChar(QChar::surrogateToUcs4(c, utf16Text.at(++i)));
        else
            receiveChar(c.unicode());
    }

    // look for z-modem indicator
    //-- someone who understands more about z-modems that I do may be able to move
    // this check into the above for loop?
    for (int i = 0; i < length; i++) {
        if (text[i] == '\030') {
            if ((length - i - 1 > 3) && (strncmp(text + i + 1, "B00", 3) == 0))
                Q_EMIT zmodemDetected();
        }
    }
}

// OLDER VERSION
// This version of onRcvBlock was commented out because
//     a)  It decoded incoming characters one-by-one, which is slow in the current version of Qt (4.2 tech preview)
//     b)  It messed up decoding of non-ASCII characters, with the result that (for example) chinese characters
//         were not printed properly.
//
// There is something about stopping the _decoder if "we get a control code halfway a multi-byte sequence" (see below)
// which hasn't been ported into the newer function (above).  Hopefully someone who understands this better
// can find an alternative way of handling the check.

/*void Emulation::onRcvBlock(const char *s, int len)
{
  Q_EMIT notifySessionState(NOTIFYACTIVITY);

  bufferedUpdate();
  for (int i = 0; i < len; i++)
  {

    QString result = _decoder->toUnicode(&s[i],1);
    int reslen = result.length();

    // If we get a control code halfway a multi-byte sequence
    // we flush the _decoder and continue with the control code.
    if ((s[i] < 32) && (s[i] > 0))
    {
       // Flush _decoder
       while(!result.length())
          result = _decoder->toUnicode(&s[i],1);
       reslen = 1;
       result.resize(reslen);
       result[0] = QChar(s[i]);
    }

    for (int j = 0; j < reslen; j++)
    {
      if (result[j].characterategory() == QChar::Mark_NonSpacing)
         _currentScreen->compose(result.mid(j,1));
      else
         onRcvChar(result[j].unicode());
    }
    if (s[i] == '\030')
    {
      if ((len-i-1 > 3) && (strncmp(s+i+1, "B00", 3) == 0))
          Q_EMIT zmodemDetected();
    }
  }
}*/

void Emulation::writeToStream(TerminalCharacterDecoder *_decoder, int startLine, int endLine)
{
    _currentScreen->writeLinesToStream(_decoder, startLine, endLine);
}

void Emulation::writeToStream(TerminalCharacterDecoder *_decoder)
{
    _currentScreen->writeLinesToStream(_decoder, 0, _currentScreen->getHistLines());
}

int Emulation::lineCount() const
{
    // sum number of lines currently on _screen plus number of lines in history
    return _currentScreen->getLines() + _currentScreen->getHistLines();
}

#define BULK_TIMEOUT1 10
#define BULK_TIMEOUT2 40

void Emulation::showBulk()
{
    _bulkTimer1.stop();
    _bulkTimer2.stop();

    Q_EMIT outputChanged();

    _currentScreen->resetScrolledLines();
    _currentScreen->resetDroppedLines();
}

void Emulation::bufferedUpdate()
{
    _bulkTimer1.setSingleShot(true);
    _bulkTimer1.start(BULK_TIMEOUT1);
    if (!_bulkTimer2.isActive()) {
        _bulkTimer2.setSingleShot(true);
        _bulkTimer2.start(BULK_TIMEOUT2);
    }
}

char Emulation::eraseChar() const
{
    return '\b';
}

void Emulation::setImageSize(int lines, int columns)
{
    if ((lines < 1) || (columns < 1))
        return;

    QSize screenSize[2] = {QSize(_primaryScreen->getColumns(), _primaryScreen->getLines()),
                           QSize(_alternateScreen->getColumns(), _alternateScreen->getLines())};
    QSize newSize(columns, lines);

    if (newSize == screenSize[0] && newSize == screenSize[1])
        return;

    _primaryScreen->resizeImage(lines, columns);
    _alternateScreen->resizeImage(lines, columns);

    Q_EMIT imageSizeChanged(lines, columns);

    bufferedUpdate();
}

QSize Emulation::imageSize() const
{
    return {_currentScreen->getColumns(), _currentScreen->getLines()};
}

// (patched) see the header
ushort ExtendedCharTable::createExtendedChar(QStringView text)
{
    const std::u16string_view sequence(text.utf16(), text.size());
    if (const auto it = _keys.find(sequence); it != _keys.end())
        return it->second;

    if (sequence.empty())
        return 0;
    if (_untilNextRemoval > 0)
        --_untilNextRemoval;
    if (_freeKeys.empty() && _entries.size() == Capacity) {
        // To look through all cells takes a moment, so not again and again
        // when most of the entries are in use.
        if (_untilNextRemoval > 0)
            return 0;
        removeUnused();
        if (_freeKeys.size() < Capacity / 4)
            _untilNextRemoval = Capacity / 4;
        if (_freeKeys.empty())
            return 0;
    }

    ushort key;
    if (_freeKeys.empty()) {
        key = ushort(FirstKey + _entries.size());
        _entries.emplace_back(sequence);
    } else {
        key = _freeKeys.back();
        _freeKeys.pop_back();
        _entries[key - FirstKey] = sequence;
    }
    _keys.emplace(_entries[key - FirstKey], key);
    return key;
}

QStringView ExtendedCharTable::lookupExtendedChar(ushort key) const
{
    const size_t index = size_t(key) - FirstKey;
    return key >= FirstKey && index < _entries.size() ? QStringView(_entries[index]) : QStringView();
}

void ExtendedCharTable::removeUnused()
{
    _used.reset();
    for (const User *user : _users)
        user->markExtendedChars(*this);

    for (size_t index = 0; index < _entries.size(); ++index) {
        std::u16string &entry = _entries[index];
        if (entry.empty() || _used.test(FirstKey + index))
            continue;
        _keys.erase(entry);
        std::u16string().swap(entry);
        _freeKeys.push_back(ushort(FirstKey + index));
    }
}

ExtendedCharTable::User::User()
{
    instance._users.push_back(this);
}

ExtendedCharTable::User::~User()
{
    std::erase(instance._users, this);
}

// global instance
ExtendedCharTable &ExtendedCharTable::instance = *new ExtendedCharTable;

// #include "Emulation.moc"
