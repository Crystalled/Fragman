#include "core/HotkeyManager.h"
#include "core/ConfigManager.h"
#ifdef __linux__
#include "core/LinuxHotkeyBackend.h"
#endif

#include <QCoreApplication>
#include <QMap>
#include <QStringList>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <cstddef>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace fragman {

namespace {

constexpr quint32 kMouse3Code = 0x1000;
constexpr quint32 kMouse4Code = 0x1001;
constexpr quint32 kMouse5Code = 0x1002;
constexpr quint32 kVkBackspace = 0x08;
constexpr quint32 kVkTab = 0x09;
constexpr quint32 kVkReturn = 0x0D;
constexpr quint32 kVkPause = 0x13;
constexpr quint32 kVkCapsLock = 0x14;
constexpr quint32 kVkEscape = 0x1B;
constexpr quint32 kVkSpace = 0x20;
constexpr quint32 kVkPageUp = 0x21;
constexpr quint32 kVkPageDown = 0x22;
constexpr quint32 kVkEnd = 0x23;
constexpr quint32 kVkHome = 0x24;
constexpr quint32 kVkLeft = 0x25;
constexpr quint32 kVkUp = 0x26;
constexpr quint32 kVkRight = 0x27;
constexpr quint32 kVkDown = 0x28;
constexpr quint32 kVkPrintScreen = 0x2C;
constexpr quint32 kVkInsert = 0x2D;
constexpr quint32 kVkDelete = 0x2E;
constexpr quint32 kVkApps = 0x5D;
constexpr quint32 kVkNumpad0 = 0x60;
constexpr quint32 kVkNumpad9 = 0x69;
constexpr quint32 kVkMultiply = 0x6A;
constexpr quint32 kVkAdd = 0x6B;
constexpr quint32 kVkSubtract = 0x6D;
constexpr quint32 kVkDecimal = 0x6E;
constexpr quint32 kVkDivide = 0x6F;
constexpr quint32 kVkF1 = 0x70;
constexpr quint32 kVkNumLock = 0x90;
constexpr quint32 kVkScrollLock = 0x91;
constexpr quint32 kVkOem1 = 0xBA;
constexpr quint32 kVkOemPlus = 0xBB;
constexpr quint32 kVkOemComma = 0xBC;
constexpr quint32 kVkOemMinus = 0xBD;
constexpr quint32 kVkOemPeriod = 0xBE;
constexpr quint32 kVkOem2 = 0xBF;
constexpr quint32 kVkOem3 = 0xC0;
constexpr quint32 kVkOem4 = 0xDB;
constexpr quint32 kVkOem5 = 0xDC;
constexpr quint32 kVkOem6 = 0xDD;
constexpr quint32 kVkOem7 = 0xDE;
constexpr quint32 kVkOem8 = 0xDF;
constexpr quint32 kVkOem102 = 0xE2;
constexpr qint64 kCaptureCooldownMs = 300;
constexpr qint64 kNativeActionDedupeMs = 250;
constexpr int kAsyncKeyPollIntervalMs = 35;

bool isPureModifierVk(quint32 vk)
{
    return vk == 0x10 || vk == 0x11 || vk == 0x12 ||
           vk == 0xA0 || vk == 0xA1 || vk == 0xA2 ||
           vk == 0xA3 || vk == 0xA4 || vk == 0xA5 ||
           vk == 0x5B || vk == 0x5C;
}

bool isDisallowedRawVk(quint32 vk)
{
    return vk == 0 || vk == 0xFF || vk == 0x01 || vk == 0x02 || isPureModifierVk(vk);
}

QStringList modifierTokens(quint32 mods)
{
    QStringList parts;
    if (mods & HotkeyManager::ModCtrl) {
        parts << QStringLiteral("Ctrl");
    }
    if (mods & HotkeyManager::ModAlt) {
        parts << QStringLiteral("Alt");
    }
    if (mods & HotkeyManager::ModShift) {
        parts << QStringLiteral("Shift");
    }
    if (mods & HotkeyManager::ModWin) {
        parts << QStringLiteral("Win");
    }
    return parts;
}

#ifdef _WIN32
UINT toWin32Modifiers(quint32 mods)
{
    UINT winMods = MOD_NOREPEAT;
    if (mods & HotkeyManager::ModAlt) {
        winMods |= MOD_ALT;
    }
    if (mods & HotkeyManager::ModCtrl) {
        winMods |= MOD_CONTROL;
    }
    if (mods & HotkeyManager::ModShift) {
        winMods |= MOD_SHIFT;
    }
    if (mods & HotkeyManager::ModWin) {
        winMods |= MOD_WIN;
    }
    return winMods;
}

quint32 currentWin32Modifiers()
{
    quint32 mods = HotkeyManager::ModNone;
    if ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) {
        mods |= HotkeyManager::ModAlt;
    }
    if ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) {
        mods |= HotkeyManager::ModCtrl;
    }
    if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) {
        mods |= HotkeyManager::ModShift;
    }
    if (((GetAsyncKeyState(VK_LWIN) & 0x8000) != 0) ||
        ((GetAsyncKeyState(VK_RWIN) & 0x8000) != 0)) {
        mods |= HotkeyManager::ModWin;
    }
    return mods;
}

quint32 resolveRawKeyboardVk(const RAWKEYBOARD& kb)
{
    const USHORT vkey = kb.VKey;
    if (isDisallowedRawVk(vkey)) {
        return 0;
    }
    if ((kb.Flags & RI_KEY_E1) != 0 && (vkey == VK_PAUSE || vkey == VK_NUMLOCK)) {
        return VK_PAUSE;
    }
    if (vkey == VK_CANCEL) {
        return VK_PAUSE;
    }
    if (vkey == VK_SNAPSHOT) {
        return VK_SNAPSHOT;
    }
    if ((kb.Flags & RI_KEY_E0) == 0) {
        switch (vkey) {
        case VK_INSERT:
            return VK_NUMPAD0;
        case VK_END:
            return VK_NUMPAD1;
        case VK_DOWN:
            return VK_NUMPAD2;
        case VK_NEXT:
            return VK_NUMPAD3;
        case VK_LEFT:
            return VK_NUMPAD4;
        case VK_CLEAR:
            return VK_NUMPAD5;
        case VK_RIGHT:
            return VK_NUMPAD6;
        case VK_HOME:
            return VK_NUMPAD7;
        case VK_UP:
            return VK_NUMPAD8;
        case VK_PRIOR:
            return VK_NUMPAD9;
        case VK_DELETE:
            return VK_DECIMAL;
        default:
            break;
        }
    }
    return static_cast<quint32>(vkey);
}
#endif

struct ParsedKeyResult {
    bool valid = false;
    bool isMouse = false;
    quint32 vk = 0;
    QString canonicalName;
};

ParsedKeyResult parseKeyToken(const QString& token)
{
    const QString upper = token.trimmed().toUpper();
    if (upper.isEmpty()) {
        return {};
    }

    if (upper == QStringLiteral("MOUSE3") || upper == QStringLiteral("MBUTTON") || upper == QStringLiteral("MIDDLEBUTTON")) {
        return {true, true, kMouse3Code, QStringLiteral("Mouse3")};
    }
    if (upper == QStringLiteral("MOUSE4") || upper == QStringLiteral("XBUTTON1")) {
        return {true, true, kMouse4Code, QStringLiteral("Mouse4")};
    }
    if (upper == QStringLiteral("MOUSE5") || upper == QStringLiteral("XBUTTON2")) {
        return {true, true, kMouse5Code, QStringLiteral("Mouse5")};
    }

    if (upper.size() == 1) {
        const ushort ch = upper.at(0).unicode();
        if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
            return {true, false, static_cast<quint32>(ch), upper};
        }
    }

    if (upper.startsWith(QLatin1Char('F')) && upper.size() <= 3) {
        bool ok = false;
        const int fNum = upper.mid(1).toInt(&ok);
        if (ok && fNum >= 1 && fNum <= 24) {
            return {true, false, kVkF1 + static_cast<quint32>(fNum - 1), QStringLiteral("F%1").arg(fNum)};
        }
    }

    if (upper.startsWith(QStringLiteral("NUMPAD")) && upper.size() == 7) {
        const ushort digit = upper.at(6).unicode();
        if (digit >= '0' && digit <= '9') {
            const int n = digit - '0';
            return {true, false, kVkNumpad0 + static_cast<quint32>(n), QStringLiteral("Num%1").arg(n)};
        }
    }
    if (upper.startsWith(QStringLiteral("NUM")) && upper.size() == 4) {
        const ushort digit = upper.at(3).unicode();
        if (digit >= '0' && digit <= '9') {
            const int n = digit - '0';
            return {true, false, kVkNumpad0 + static_cast<quint32>(n), QStringLiteral("Num%1").arg(n)};
        }
    }

    if (upper == QStringLiteral("NUMADD") || upper == QStringLiteral("NUMPADADD") || upper == QStringLiteral("NUMPLUS")) {
        return {true, false, kVkAdd, QStringLiteral("NumAdd")};
    }
    if (upper == QStringLiteral("NUMSUB") || upper == QStringLiteral("NUMPADSUBTRACT") ||
        upper == QStringLiteral("NUMMINUS") || upper == QStringLiteral("NUM-")) {
        return {true, false, kVkSubtract, QStringLiteral("NumSub")};
    }
    if (upper == QStringLiteral("NUMMUL") || upper == QStringLiteral("NUMPADMULTIPLY") ||
        upper == QStringLiteral("NUMASTERISK") || upper == QStringLiteral("NUM*")) {
        return {true, false, kVkMultiply, QStringLiteral("NumMul")};
    }
    if (upper == QStringLiteral("NUMDIV") || upper == QStringLiteral("NUMPADDIVIDE") ||
        upper == QStringLiteral("NUMSLASH") || upper == QStringLiteral("NUM/")) {
        return {true, false, kVkDivide, QStringLiteral("NumDiv")};
    }
    if (upper == QStringLiteral("NUMDEC") || upper == QStringLiteral("NUMDECIMAL") ||
        upper == QStringLiteral("NUMPADDECIMAL") || upper == QStringLiteral("NUMDOT") ||
        upper == QStringLiteral("NUMPERIOD") || upper == QStringLiteral("NUM.")) {
        return {true, false, kVkDecimal, QStringLiteral("NumDec")};
    }

    if (upper == QStringLiteral("PRINT") || upper == QStringLiteral("PRINTSCREEN") ||
        upper == QStringLiteral("PRTSC") || upper == QStringLiteral("PRTSCR") ||
        upper == QStringLiteral("PRTSCN") || upper == QStringLiteral("SYSREQ") ||
        upper == QStringLiteral("SNAPSHOT")) {
        return {true, false, kVkPrintScreen, QStringLiteral("Print")};
    }
    if (upper == QStringLiteral("SPACE")) {
        return {true, false, kVkSpace, QStringLiteral("Space")};
    }
    if (upper == QStringLiteral("TAB")) {
        return {true, false, kVkTab, QStringLiteral("Tab")};
    }
    if (upper == QStringLiteral("ENTER") || upper == QStringLiteral("RETURN")) {
        return {true, false, kVkReturn, QStringLiteral("Enter")};
    }
    if (upper == QStringLiteral("BACKSPACE") || upper == QStringLiteral("BACK")) {
        return {true, false, kVkBackspace, QStringLiteral("Backspace")};
    }
    if (upper == QStringLiteral("ESC") || upper == QStringLiteral("ESCAPE")) {
        return {true, false, kVkEscape, QStringLiteral("Esc")};
    }
    if (upper == QStringLiteral("INSERT") || upper == QStringLiteral("INS")) {
        return {true, false, kVkInsert, QStringLiteral("Insert")};
    }
    if (upper == QStringLiteral("DELETE") || upper == QStringLiteral("DEL")) {
        return {true, false, kVkDelete, QStringLiteral("Delete")};
    }
    if (upper == QStringLiteral("HOME")) {
        return {true, false, kVkHome, QStringLiteral("Home")};
    }
    if (upper == QStringLiteral("END")) {
        return {true, false, kVkEnd, QStringLiteral("End")};
    }
    if (upper == QStringLiteral("PAGEUP") || upper == QStringLiteral("PGUP")) {
        return {true, false, kVkPageUp, QStringLiteral("PageUp")};
    }
    if (upper == QStringLiteral("PAGEDOWN") || upper == QStringLiteral("PGDN")) {
        return {true, false, kVkPageDown, QStringLiteral("PageDown")};
    }
    if (upper == QStringLiteral("LEFT")) {
        return {true, false, kVkLeft, QStringLiteral("Left")};
    }
    if (upper == QStringLiteral("UP")) {
        return {true, false, kVkUp, QStringLiteral("Up")};
    }
    if (upper == QStringLiteral("RIGHT")) {
        return {true, false, kVkRight, QStringLiteral("Right")};
    }
    if (upper == QStringLiteral("DOWN")) {
        return {true, false, kVkDown, QStringLiteral("Down")};
    }
    if (upper == QStringLiteral("PAUSE") || upper == QStringLiteral("BREAK")) {
        return {true, false, kVkPause, QStringLiteral("Pause")};
    }
    if (upper == QStringLiteral("CAPSLOCK") || upper == QStringLiteral("CAPS")) {
        return {true, false, kVkCapsLock, QStringLiteral("CapsLock")};
    }
    if (upper == QStringLiteral("SCROLLLOCK") || upper == QStringLiteral("SCRLK")) {
        return {true, false, kVkScrollLock, QStringLiteral("ScrollLock")};
    }
    if (upper == QStringLiteral("NUMLOCK")) {
        return {true, false, kVkNumLock, QStringLiteral("NumLock")};
    }
    if (upper == QStringLiteral("MENU") || upper == QStringLiteral("APPS")) {
        return {true, false, kVkApps, QStringLiteral("Menu")};
    }

    if (upper == QStringLiteral("SEMICOLON") || upper == QStringLiteral(";") || upper == QStringLiteral("OEM1")) {
        return {true, false, kVkOem1, QStringLiteral("Semicolon")};
    }
    if (upper == QStringLiteral("EQUALS") || upper == QStringLiteral("EQUAL") ||
        upper == QStringLiteral("=") || upper == QStringLiteral("PLUS") || upper == QStringLiteral("OEMPLUS")) {
        return {true, false, kVkOemPlus, QStringLiteral("Equals")};
    }
    if (upper == QStringLiteral("COMMA") || upper == QStringLiteral(",") || upper == QStringLiteral("OEMCOMMA")) {
        return {true, false, kVkOemComma, QStringLiteral("Comma")};
    }
    if (upper == QStringLiteral("MINUS") || upper == QStringLiteral("-") || upper == QStringLiteral("OEMMINUS")) {
        return {true, false, kVkOemMinus, QStringLiteral("Minus")};
    }
    if (upper == QStringLiteral("PERIOD") || upper == QStringLiteral(".") || upper == QStringLiteral("OEMPERIOD")) {
        return {true, false, kVkOemPeriod, QStringLiteral("Period")};
    }
    if (upper == QStringLiteral("SLASH") || upper == QStringLiteral("/") || upper == QStringLiteral("OEM2")) {
        return {true, false, kVkOem2, QStringLiteral("Slash")};
    }
    if (upper == QStringLiteral("GRAVE") || upper == QStringLiteral("`") ||
        upper == QStringLiteral("TILDE") || upper == QStringLiteral("OEM3")) {
        return {true, false, kVkOem3, QStringLiteral("Grave")};
    }
    if (upper == QStringLiteral("BRACKETLEFT") || upper == QStringLiteral("[") || upper == QStringLiteral("OEM4")) {
        return {true, false, kVkOem4, QStringLiteral("BracketLeft")};
    }
    if (upper == QStringLiteral("BACKSLASH") || upper == QStringLiteral("\\") || upper == QStringLiteral("OEM5")) {
        return {true, false, kVkOem5, QStringLiteral("Backslash")};
    }
    if (upper == QStringLiteral("BRACKETRIGHT") || upper == QStringLiteral("]") || upper == QStringLiteral("OEM6")) {
        return {true, false, kVkOem6, QStringLiteral("BracketRight")};
    }
    if (upper == QStringLiteral("QUOTE") || upper == QStringLiteral("'") ||
        upper == QStringLiteral("APOSTROPHE") || upper == QStringLiteral("OEM7")) {
        return {true, false, kVkOem7, QStringLiteral("Quote")};
    }
    if (upper == QStringLiteral("OEM8")) {
        return {true, false, kVkOem8, QStringLiteral("Oem8")};
    }
    if (upper == QStringLiteral("OEM102") || upper == QStringLiteral("<") || upper == QStringLiteral("LESS")) {
        return {true, false, kVkOem102, QStringLiteral("Oem102")};
    }

    if (upper.startsWith(QStringLiteral("VK_")) && upper.size() == 5) {
        bool ok = false;
        const quint32 vk = upper.mid(3).toUInt(&ok, 16);
        if (ok && vk >= 0x08 && vk <= 0xFE && !isPureModifierVk(vk)) {
            return {true, false, vk, QStringLiteral("VK_%1").arg(vk, 2, 16, QLatin1Char('0')).toUpper()};
        }
    }

    return {};
}

QString canonicalKeyNameFromWin32Vk(quint32 vk, bool isMouse)
{
    if (isMouse) {
        if (vk == kMouse3Code) {
            return QStringLiteral("Mouse3");
        }
        if (vk == kMouse4Code) {
            return QStringLiteral("Mouse4");
        }
        if (vk == kMouse5Code) {
            return QStringLiteral("Mouse5");
        }
        return {};
    }

    if (isDisallowedRawVk(vk)) {
        return {};
    }

    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        return QString(QChar(static_cast<ushort>(vk)));
    }
    if (vk >= kVkF1 && vk <= kVkF1 + 23) {
        return QStringLiteral("F%1").arg(vk - kVkF1 + 1);
    }
    if (vk >= kVkNumpad0 && vk <= kVkNumpad9) {
        return QStringLiteral("Num%1").arg(vk - kVkNumpad0);
    }

    switch (vk) {
    case kVkAdd:
        return QStringLiteral("NumAdd");
    case kVkSubtract:
        return QStringLiteral("NumSub");
    case kVkMultiply:
        return QStringLiteral("NumMul");
    case kVkDivide:
        return QStringLiteral("NumDiv");
    case kVkDecimal:
        return QStringLiteral("NumDec");
    case kVkPrintScreen:
        return QStringLiteral("Print");
    case kVkSpace:
        return QStringLiteral("Space");
    case kVkTab:
        return QStringLiteral("Tab");
    case kVkReturn:
        return QStringLiteral("Enter");
    case kVkBackspace:
        return QStringLiteral("Backspace");
    case kVkEscape:
        return QStringLiteral("Esc");
    case kVkInsert:
        return QStringLiteral("Insert");
    case kVkDelete:
        return QStringLiteral("Delete");
    case kVkHome:
        return QStringLiteral("Home");
    case kVkEnd:
        return QStringLiteral("End");
    case kVkPageUp:
        return QStringLiteral("PageUp");
    case kVkPageDown:
        return QStringLiteral("PageDown");
    case kVkLeft:
        return QStringLiteral("Left");
    case kVkUp:
        return QStringLiteral("Up");
    case kVkRight:
        return QStringLiteral("Right");
    case kVkDown:
        return QStringLiteral("Down");
    case kVkPause:
        return QStringLiteral("Pause");
    case kVkCapsLock:
        return QStringLiteral("CapsLock");
    case kVkScrollLock:
        return QStringLiteral("ScrollLock");
    case kVkNumLock:
        return QStringLiteral("NumLock");
    case kVkApps:
        return QStringLiteral("Menu");
    case kVkOem1:
        return QStringLiteral("Semicolon");
    case kVkOemPlus:
        return QStringLiteral("Equals");
    case kVkOemComma:
        return QStringLiteral("Comma");
    case kVkOemMinus:
        return QStringLiteral("Minus");
    case kVkOemPeriod:
        return QStringLiteral("Period");
    case kVkOem2:
        return QStringLiteral("Slash");
    case kVkOem3:
        return QStringLiteral("Grave");
    case kVkOem4:
        return QStringLiteral("BracketLeft");
    case kVkOem5:
        return QStringLiteral("Backslash");
    case kVkOem6:
        return QStringLiteral("BracketRight");
    case kVkOem7:
        return QStringLiteral("Quote");
    case kVkOem8:
        return QStringLiteral("Oem8");
    case kVkOem102:
        return QStringLiteral("Oem102");
    default:
        break;
    }

    if (vk >= 0x08 && vk <= 0xFE) {
        return QStringLiteral("VK_%1").arg(vk, 2, 16, QLatin1Char('0')).toUpper();
    }
    return {};
}

#ifdef _WIN32
bool isOemVk(quint32 vk)
{
    return (vk >= kVkOem1 && vk <= kVkOem3) ||
           (vk >= kVkOem4 && vk <= kVkOem8) ||
           vk == kVkOem102;
}
#endif

QString toXdgKeyToken(const QString& canonicalName)
{
    if (canonicalName.size() == 1) {
        const ushort ch = canonicalName.at(0).unicode();
        if (ch >= 'A' && ch <= 'Z') {
            return QString(QChar(static_cast<ushort>(ch - 'A' + 'a')));
        }
        if (ch >= '0' && ch <= '9') {
            return canonicalName;
        }
    }

    if (canonicalName.startsWith(QLatin1Char('F')) && canonicalName.size() <= 3) {
        bool ok = false;
        const int fNum = canonicalName.mid(1).toInt(&ok);
        if (ok && fNum >= 1 && fNum <= 24) {
            return QStringLiteral("F%1").arg(fNum);
        }
    }

    if (canonicalName.startsWith(QStringLiteral("Num")) && canonicalName.size() == 4) {
        const ushort digit = canonicalName.at(3).unicode();
        if (digit >= '0' && digit <= '9') {
            return QStringLiteral("KP_%1").arg(digit - '0');
        }
    }

    if (canonicalName == QStringLiteral("NumAdd")) return QStringLiteral("KP_Add");
    if (canonicalName == QStringLiteral("NumSub")) return QStringLiteral("KP_Subtract");
    if (canonicalName == QStringLiteral("NumMul")) return QStringLiteral("KP_Multiply");
    if (canonicalName == QStringLiteral("NumDiv")) return QStringLiteral("KP_Divide");
    if (canonicalName == QStringLiteral("NumDec")) return QStringLiteral("KP_Decimal");
    if (canonicalName == QStringLiteral("Print")) return QStringLiteral("Print");
    if (canonicalName == QStringLiteral("Space")) return QStringLiteral("space");
    if (canonicalName == QStringLiteral("Tab")) return QStringLiteral("Tab");
    if (canonicalName == QStringLiteral("Enter")) return QStringLiteral("Return");
    if (canonicalName == QStringLiteral("Backspace")) return QStringLiteral("BackSpace");
    if (canonicalName == QStringLiteral("Esc")) return QStringLiteral("Escape");
    if (canonicalName == QStringLiteral("Insert")) return QStringLiteral("Insert");
    if (canonicalName == QStringLiteral("Delete")) return QStringLiteral("Delete");
    if (canonicalName == QStringLiteral("Home")) return QStringLiteral("Home");
    if (canonicalName == QStringLiteral("End")) return QStringLiteral("End");
    if (canonicalName == QStringLiteral("PageUp")) return QStringLiteral("Prior");
    if (canonicalName == QStringLiteral("PageDown")) return QStringLiteral("Next");
    if (canonicalName == QStringLiteral("Left")) return QStringLiteral("Left");
    if (canonicalName == QStringLiteral("Up")) return QStringLiteral("Up");
    if (canonicalName == QStringLiteral("Right")) return QStringLiteral("Right");
    if (canonicalName == QStringLiteral("Down")) return QStringLiteral("Down");
    if (canonicalName == QStringLiteral("Pause")) return QStringLiteral("Pause");
    if (canonicalName == QStringLiteral("CapsLock")) return QStringLiteral("Caps_Lock");
    if (canonicalName == QStringLiteral("ScrollLock")) return QStringLiteral("Scroll_Lock");
    if (canonicalName == QStringLiteral("NumLock")) return QStringLiteral("Num_Lock");
    if (canonicalName == QStringLiteral("Menu")) return QStringLiteral("Menu");
    if (canonicalName == QStringLiteral("Semicolon")) return QStringLiteral("semicolon");
    if (canonicalName == QStringLiteral("Equals")) return QStringLiteral("equal");
    if (canonicalName == QStringLiteral("Comma")) return QStringLiteral("comma");
    if (canonicalName == QStringLiteral("Minus")) return QStringLiteral("minus");
    if (canonicalName == QStringLiteral("Period")) return QStringLiteral("period");
    if (canonicalName == QStringLiteral("Slash")) return QStringLiteral("slash");
    if (canonicalName == QStringLiteral("Grave")) return QStringLiteral("grave");
    if (canonicalName == QStringLiteral("BracketLeft")) return QStringLiteral("bracketleft");
    if (canonicalName == QStringLiteral("Backslash")) return QStringLiteral("backslash");
    if (canonicalName == QStringLiteral("BracketRight")) return QStringLiteral("bracketright");
    if (canonicalName == QStringLiteral("Quote")) return QStringLiteral("apostrophe");
    if (canonicalName == QStringLiteral("Oem102")) return QStringLiteral("less");
    return {};
}

QString normalizeXdgKeyToken(const QString& rawToken)
{
    const QString upper = rawToken.trimmed().toUpper();
    if (upper.isEmpty()) {
        return {};
    }

    if (upper.startsWith(QStringLiteral("KP_")) && upper.size() == 4) {
        const ushort d = upper.at(3).unicode();
        if (d >= '0' && d <= '9') {
            return QStringLiteral("Num%1").arg(d - '0');
        }
    }

    if (upper == QStringLiteral("KP_ADD") || upper == QStringLiteral("NUM+")) return QStringLiteral("NumAdd");
    if (upper == QStringLiteral("KP_SUBTRACT") || upper == QStringLiteral("NUM-")) return QStringLiteral("NumSub");
    if (upper == QStringLiteral("KP_MULTIPLY") || upper == QStringLiteral("NUM*")) return QStringLiteral("NumMul");
    if (upper == QStringLiteral("KP_DIVIDE") || upper == QStringLiteral("NUM/")) return QStringLiteral("NumDiv");
    if (upper == QStringLiteral("KP_DECIMAL") || upper == QStringLiteral("KP_SEPARATOR") || upper == QStringLiteral("NUM.")) {
        return QStringLiteral("NumDec");
    }
    if (upper == QStringLiteral("KP_ENTER") || upper == QStringLiteral("RETURN")) return QStringLiteral("Enter");
    if (upper == QStringLiteral("BACKSPACE")) return QStringLiteral("Backspace");
    if (upper == QStringLiteral("ESCAPE")) return QStringLiteral("Esc");
    if (upper == QStringLiteral("INS")) return QStringLiteral("Insert");
    if (upper == QStringLiteral("DEL")) return QStringLiteral("Delete");
    if (upper == QStringLiteral("PRIOR") || upper == QStringLiteral("PAGE UP") || upper == QStringLiteral("PGUP") ||
        upper == QStringLiteral("PAGE_UP")) {
        return QStringLiteral("PageUp");
    }
    if (upper == QStringLiteral("NEXT") || upper == QStringLiteral("PAGE DOWN") || upper == QStringLiteral("PGDOWN") ||
        upper == QStringLiteral("PAGE_DOWN")) {
        return QStringLiteral("PageDown");
    }
    if (upper == QStringLiteral("SYS_REQ") || upper == QStringLiteral("PRINT SCREEN")) return QStringLiteral("Print");
    if (upper == QStringLiteral("CAPS_LOCK") || upper == QStringLiteral("CAPS LOCK")) return QStringLiteral("CapsLock");
    if (upper == QStringLiteral("NUM_LOCK") || upper == QStringLiteral("NUM LOCK")) return QStringLiteral("NumLock");
    if (upper == QStringLiteral("SCROLL_LOCK") || upper == QStringLiteral("SCROLL LOCK")) return QStringLiteral("ScrollLock");
    if (upper == QStringLiteral("EQUAL") || upper == QStringLiteral("PLUS")) return QStringLiteral("Equals");
    if (upper == QStringLiteral("ASCIITILDE")) return QStringLiteral("Grave");
    if (upper == QStringLiteral("APOSTROPHE")) return QStringLiteral("Quote");
    if (upper == QStringLiteral("LESS")) return QStringLiteral("Oem102");
    return rawToken.trimmed();
}

QString firstPortalTriggerSegment(const QString& desc)
{
    QString trimmed = desc.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }

    const int nlIdx = trimmed.indexOf(QLatin1Char('\n'));
    if (nlIdx >= 0) {
        trimmed = trimmed.left(nlIdx).trimmed();
    }
    const int semiIdx = trimmed.indexOf(QStringLiteral("; "));
    if (semiIdx >= 0) {
        trimmed = trimmed.left(semiIdx).trimmed();
    }
    const int commaIdx = trimmed.indexOf(QStringLiteral(", "));
    if (commaIdx >= 0) {
        trimmed = trimmed.left(commaIdx).trimmed();
    }
    return trimmed;
}

QString formatKeyDisplayToken(const QString& canonicalName, quint32 vk, bool isMouse)
{
    if (isMouse) {
        return canonicalName;
    }

    if (canonicalName == QStringLiteral("NumAdd")) {
        return QStringLiteral("Num+");
    }
    if (canonicalName == QStringLiteral("NumSub")) {
        return QStringLiteral("Num-");
    }
    if (canonicalName == QStringLiteral("NumMul")) {
        return QStringLiteral("Num*");
    }
    if (canonicalName == QStringLiteral("NumDiv")) {
        return QStringLiteral("Num/");
    }
    if (canonicalName == QStringLiteral("NumDec")) {
        return QStringLiteral("Num.");
    }

#ifdef _WIN32
    if (isOemVk(vk)) {
        const UINT mapped = MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR) & 0xFFFFu;
        if (mapped > 0x20u && mapped != 0x7Fu) {
            return QString(QChar(static_cast<ushort>(mapped))).toUpper();
        }
    }
#else
    (void)vk;
#endif

    if (canonicalName == QStringLiteral("Semicolon")) {
        return QStringLiteral(";");
    }
    if (canonicalName == QStringLiteral("Equals")) {
        return QStringLiteral("=");
    }
    if (canonicalName == QStringLiteral("Comma")) {
        return QStringLiteral(",");
    }
    if (canonicalName == QStringLiteral("Minus")) {
        return QStringLiteral("-");
    }
    if (canonicalName == QStringLiteral("Period")) {
        return QStringLiteral(".");
    }
    if (canonicalName == QStringLiteral("Slash")) {
        return QStringLiteral("/");
    }
    if (canonicalName == QStringLiteral("Grave")) {
        return QStringLiteral("`");
    }
    if (canonicalName == QStringLiteral("BracketLeft")) {
        return QStringLiteral("[");
    }
    if (canonicalName == QStringLiteral("Backslash")) {
        return QStringLiteral("\\");
    }
    if (canonicalName == QStringLiteral("BracketRight")) {
        return QStringLiteral("]");
    }
    if (canonicalName == QStringLiteral("Quote")) {
        return QStringLiteral("'");
    }
    if (canonicalName == QStringLiteral("Oem102")) {
        return QStringLiteral("<");
    }

    return canonicalName;
}

}

HotkeyManager::HotkeyManager(ConfigManager* config, QObject* parent)
    : QObject(parent)
    , m_config(config)
{
}

HotkeyManager::~HotkeyManager()
{
    shutdown();
}

bool HotkeyManager::initialize(bool registerNativeHooks)
{
    m_nativeHooksEnabled = registerNativeHooks;
    loadFromConfig();
    if (m_nativeHooksEnabled) {
        registerNativeHotkeys();
    }
    return true;
}

void HotkeyManager::shutdown()
{
    m_capturing = false;
    m_capturePreview.clear();
    m_pressedRawVks.clear();
    unregisterNativeHotkeys();
}

QString HotkeyManager::configKeyForAction(HotkeyAction action)
{
    switch (action) {
    case HotkeyAction::SaveReplay:
        return QStringLiteral("saveReplay");
    case HotkeyAction::ToggleReplay:
        return QStringLiteral("toggleReplay");
    case HotkeyAction::ToggleRecording:
        return QStringLiteral("toggleRecording");
    case HotkeyAction::CaptureFullscreen:
        return QStringLiteral("captureFullscreen");
    case HotkeyAction::CaptureRegion:
        return QStringLiteral("captureRegion");
    case HotkeyAction::AddBookmark:
        return QStringLiteral("addBookmark");
    case HotkeyAction::SaveLongReplay:
        return QStringLiteral("saveLongReplay");
    case HotkeyAction::EditScreenshot:
        return QStringLiteral("editScreenshot");
    }
    return {};
}

// The defaults up to 0.2.1. NVIDIA App and AMD Software use the same keys.
static QString oldDefaultSequence(HotkeyManager::HotkeyAction action)
{
    using Action = HotkeyManager::HotkeyAction;
    switch (action) {
    case Action::SaveReplay:
        return QStringLiteral("Alt+F10");
    case Action::ToggleReplay:
        return QStringLiteral("Alt+F9");
    case Action::ToggleRecording:
        return QStringLiteral("Alt+F8");
    case Action::CaptureRegion:
        return QStringLiteral("Ctrl+Shift+S");
    case Action::SaveLongReplay:
        return QStringLiteral("Alt+Shift+F10");
    case Action::EditScreenshot:
        return QStringLiteral("Ctrl+Shift+E");
    default:
        return {};
    }
}

QString HotkeyManager::defaultSequence(HotkeyAction action)
{
    switch (action) {
    case HotkeyAction::SaveReplay:
        return QStringLiteral("Alt+Insert");
    case HotkeyAction::ToggleReplay:
        return QStringLiteral("Alt+PageUp");
    case HotkeyAction::ToggleRecording:
        return QStringLiteral("Alt+PageDown");
    case HotkeyAction::CaptureFullscreen:
        return QStringLiteral("Ctrl+Shift+Print");
    case HotkeyAction::CaptureRegion:
        return QStringLiteral("Alt+Shift+S");
    case HotkeyAction::AddBookmark:
        return QStringLiteral("Alt+B");
    case HotkeyAction::SaveLongReplay:
        return QStringLiteral("Alt+Shift+Insert");
    case HotkeyAction::EditScreenshot:
        return QStringLiteral("Alt+Shift+E");
    }
    return {};
}

QString HotkeyManager::actionDisplayName(HotkeyAction action)
{
    switch (action) {
    case HotkeyAction::SaveReplay:
        return tr("Anlık Tekrarı Kaydet");
    case HotkeyAction::ToggleReplay:
        return tr("Anlık Tekrarı Aç / Kapat");
    case HotkeyAction::ToggleRecording:
        return tr("Kaydı Başlat / Durdur");
    case HotkeyAction::CaptureFullscreen:
        return tr("Tam Ekran Görüntüsü");
    case HotkeyAction::CaptureRegion:
        return tr("Alan Seçimli Ekran Görüntüsü");
    case HotkeyAction::AddBookmark:
        return tr("Yer İmi Ekle");
    case HotkeyAction::SaveLongReplay:
        return tr("Anlık Tekrarı 2 Kat Uzun Kaydet");
    case HotkeyAction::EditScreenshot:
        return tr("Ekran Görüntüsünü Düzenleyerek Al");
    }
    return {};
}

HotkeyManager::HotkeyBinding HotkeyManager::parseSequence(
    HotkeyAction action,
    const QString& configKey,
    const QString& rawSequence)
{
    HotkeyBinding binding;
    binding.action = action;
    binding.configKey = configKey;

    const QString trimmed = rawSequence.trimmed();
    if (trimmed.isEmpty()) {
        return binding;
    }

    QStringList parts = trimmed.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    if (trimmed == QStringLiteral("+") || trimmed.endsWith(QStringLiteral("++"))) {
        parts.append(QStringLiteral("Equals"));
    }
    if (parts.isEmpty()) {
        return binding;
    }

    quint32 mods = ModNone;
    QString keyPart;
    for (int i = 0; i < parts.size(); ++i) {
        const QString part = parts.at(i).trimmed();
        const QString upper = part.toUpper();

        if (i < parts.size() - 1) {
            if (upper == QStringLiteral("CTRL") || upper == QStringLiteral("CONTROL")) {
                mods |= ModCtrl;
            } else if (upper == QStringLiteral("ALT")) {
                mods |= ModAlt;
            } else if (upper == QStringLiteral("SHIFT")) {
                mods |= ModShift;
            } else if (upper == QStringLiteral("WIN") || upper == QStringLiteral("META") || upper == QStringLiteral("SUPER")) {
                mods |= ModWin;
            } else {
                return binding;
            }
        } else {
            keyPart = part;
        }
    }

    const ParsedKeyResult parsed = parseKeyToken(keyPart);
    if (!parsed.valid) {
        return binding;
    }

    QStringList canonicalParts = modifierTokens(mods);
    canonicalParts << parsed.canonicalName;

    binding.sequence = canonicalParts.join(QLatin1Char('+'));
    binding.isMouseButton = parsed.isMouse;
    binding.modifiers = mods;
    binding.virtualKey = parsed.vk;
    binding.valid = true;
    return binding;
}

QString HotkeyManager::formatDisplaySequence(const HotkeyBinding& binding)
{
    if (!binding.valid || binding.sequence.isEmpty()) {
        return {};
    }

    const int plusIdx = binding.sequence.lastIndexOf(QLatin1Char('+'));
    const QString keyCanonical = (plusIdx >= 0) ? binding.sequence.mid(plusIdx + 1) : binding.sequence;
    const QString prefix = (plusIdx >= 0) ? binding.sequence.left(plusIdx + 1) : QString();
    return prefix + formatKeyDisplayToken(keyCanonical, binding.virtualKey, binding.isMouseButton);
}

QString HotkeyManager::toXdgPreferredTrigger(const HotkeyBinding& binding)
{
    if (!binding.valid || binding.isMouseButton) {
        return {};
    }

    QString keyCanonical;
    if (!binding.sequence.isEmpty()) {
        const int plusIdx = binding.sequence.lastIndexOf(QLatin1Char('+'));
        keyCanonical = (plusIdx >= 0) ? binding.sequence.mid(plusIdx + 1) : binding.sequence;
    }
    if (keyCanonical.isEmpty()) {
        keyCanonical = canonicalKeyNameFromWin32Vk(binding.virtualKey, false);
    }

    const QString xdgKey = toXdgKeyToken(keyCanonical);
    if (xdgKey.isEmpty()) {
        return {};
    }

    QStringList parts;
    if (binding.modifiers & ModCtrl) {
        parts << QStringLiteral("CTRL");
    }
    if (binding.modifiers & ModAlt) {
        parts << QStringLiteral("ALT");
    }
    if (binding.modifiers & ModShift) {
        parts << QStringLiteral("SHIFT");
    }
    if (binding.modifiers & ModWin) {
        parts << QStringLiteral("LOGO");
    }
    parts << xdgKey;
    return parts.join(QLatin1Char('+'));
}

QString HotkeyManager::fromXdgTriggerDescription(const QString& desc)
{
    const QString segment = firstPortalTriggerSegment(desc);
    if (segment.isEmpty()) {
        return {};
    }

    QStringList parts = segment.split(QLatin1Char('+'), Qt::SkipEmptyParts);
    if (segment == QStringLiteral("+") || segment.endsWith(QStringLiteral("++"))) {
        parts.append(QStringLiteral("Equals"));
    } else if (segment.endsWith(QStringLiteral("Num+"), Qt::CaseInsensitive) && !parts.isEmpty()) {
        parts.last() = QStringLiteral("NumAdd");
    }
    if (parts.isEmpty()) {
        return {};
    }

    QStringList normalizedParts;
    normalizedParts.reserve(parts.size());
    bool allModifiersRecognized = true;

    for (int i = 0; i < parts.size() - 1; ++i) {
        const QString modRaw = parts.at(i).trimmed();
        const QString modUpper = modRaw.toUpper();
        if (modUpper == QStringLiteral("CTRL") || modUpper == QStringLiteral("CONTROL") ||
            modUpper == QStringLiteral("PRIMARY")) {
            normalizedParts << QStringLiteral("Ctrl");
        } else if (modUpper == QStringLiteral("ALT") || modUpper == QStringLiteral("MOD1")) {
            normalizedParts << QStringLiteral("Alt");
        } else if (modUpper == QStringLiteral("SHIFT")) {
            normalizedParts << QStringLiteral("Shift");
        } else if (modUpper == QStringLiteral("LOGO") || modUpper == QStringLiteral("SUPER") ||
                   modUpper == QStringLiteral("META") || modUpper == QStringLiteral("WIN") ||
                   modUpper == QStringLiteral("MOD4")) {
            normalizedParts << QStringLiteral("Win");
        } else {
            allModifiersRecognized = false;
            normalizedParts << modRaw;
        }
    }

    const QString keyNormalized = normalizeXdgKeyToken(parts.last());
    if (keyNormalized.isEmpty()) {
        return {};
    }
    normalizedParts << keyNormalized;

    const QString candidate = normalizedParts.join(QLatin1Char('+'));
    if (allModifiersRecognized) {
        const HotkeyBinding parsed = parseSequence(HotkeyAction::SaveReplay, QString(), candidate);
        if (parsed.valid) {
            return parsed.sequence;
        }
    }
    return candidate;
}

QString HotkeyManager::sequenceFromWin32Key(quint32 modifiers, quint32 virtualKey, bool isMouseButton)
{
    const QString keyName = canonicalKeyNameFromWin32Vk(virtualKey, isMouseButton);
    if (keyName.isEmpty()) {
        return {};
    }
    QStringList parts = modifierTokens(modifiers);
    parts << keyName;
    return parts.join(QLatin1Char('+'));
}

void HotkeyManager::loadFromConfig()
{
    const std::array<HotkeyAction, kActionCount> actions{{
        HotkeyAction::SaveReplay,
        HotkeyAction::SaveLongReplay,
        HotkeyAction::ToggleReplay,
        HotkeyAction::ToggleRecording,
        HotkeyAction::CaptureFullscreen,
        HotkeyAction::CaptureRegion,
        HotkeyAction::EditScreenshot,
        HotkeyAction::AddBookmark,
    }};

    m_bindings.clear();
    for (const HotkeyAction action : actions) {
        const QString key = configKeyForAction(action);
        const QString defSeq = standardBinding(action).sequence;
        const QString configured = m_config
            ? m_config->value(QStringLiteral("hotkeys"), key, defSeq).toString()
            : defSeq;
        m_bindings.append(parseSequence(action, key, configured));
        if (m_config && action == HotkeyAction::SaveLongReplay) {
            m_config->setValue(QStringLiteral("hotkeys"), key, m_bindings.last().sequence);
        }
    }

    const QList<HotkeyBinding> replaced = replacedDefaults();
    for (const HotkeyBinding& next : replaced) {
        for (HotkeyBinding& b : m_bindings) {
            if (b.action == next.action) {
                b = next;
            }
        }
        m_config->setValue(QStringLiteral("hotkeys"), next.configKey, next.sequence);
    }

    detectConflicts();
    emit bindingsChanged();
}

bool HotkeyManager::saveToConfig() const
{
    if (!m_config) {
        return false;
    }

    bool ok = true;
    for (const HotkeyBinding& b : m_bindings) {
        ok = m_config->setValue(QStringLiteral("hotkeys"), b.configKey, b.sequence) && ok;
    }
    return ok;
}

void HotkeyManager::detectConflicts()
{
    const int previousConflicts = m_conflictCount;
    QMap<QString, int> counts;
    for (const HotkeyBinding& b : m_bindings) {
        if (b.valid && !b.sequence.isEmpty()) {
            counts[b.sequence] += 1;
        }
    }

    int conflictedCount = 0;
    for (HotkeyBinding& b : m_bindings) {
        const bool isConflicted = b.valid && counts.value(b.sequence, 0) > 1;
        b.conflicted = isConflicted;
        if (isConflicted) {
            ++conflictedCount;
        }
    }

    m_conflictCount = conflictedCount;
    if (m_conflictCount != previousConflicts) {
        emit conflictsChanged();
    }
}

bool HotkeyManager::setBinding(HotkeyAction action, const QString& sequence)
{
    const QString key = configKeyForAction(action);
    const HotkeyBinding parsed = parseSequence(action, key, sequence);
    return parsed.valid && applyBindings({parsed});
}

bool HotkeyManager::clearBinding(HotkeyAction action)
{
    return applyBindings({parseSequence(action, configKeyForAction(action), QString())});
}

HotkeyManager::HotkeyBinding HotkeyManager::standardBinding(HotkeyAction action) const
{
    return standardBinding(action, binding(HotkeyAction::SaveReplay));
}

HotkeyManager::HotkeyBinding HotkeyManager::standardBinding(HotkeyAction action, const HotkeyBinding& save)
{
    QString sequence = defaultSequence(action);
    // The long save sits next to the normal one. Shift alone would take keys like Shift+Insert from other apps.
    if (action == HotkeyAction::SaveLongReplay && save.valid && !(save.modifiers & ModShift)) {
        const quint32 modifiers = save.modifiers == ModNone ? quint32(ModAlt) : save.modifiers;
        sequence = sequenceFromWin32Key(modifiers | ModShift, save.virtualKey, save.isMouseButton);
    }
    return parseSequence(action, configKeyForAction(action), sequence);
}

QList<HotkeyManager::HotkeyBinding> HotkeyManager::replacedDefaults() const
{
    if (!m_config || m_config->value(QStringLiteral("general"), QStringLiteral("keysVersion"), 2).toInt() >= 2) {
        return {};
    }
    const auto taken = [this](const HotkeyBinding& next) {
        return std::any_of(m_bindings.cbegin(), m_bindings.cend(), [&next](const HotkeyBinding& b) {
            return b.action != next.action && b.sequence == next.sequence;
        });
    };

    QList<HotkeyBinding> replaced;
    HotkeyBinding save = binding(HotkeyAction::SaveReplay);
    const QString besideSave = save.valid && save.modifiers == ModNone
        ? sequenceFromWin32Key(ModShift, save.virtualKey, save.isMouseButton)
        : QString();
    // The save key comes first in the list, the long one follows it.
    for (const HotkeyBinding& b : m_bindings) {
        const bool untouched = !b.sequence.isEmpty() &&
            (b.sequence == oldDefaultSequence(b.action) ||
             (b.action == HotkeyAction::SaveLongReplay && b.sequence == besideSave));
        const HotkeyBinding next = standardBinding(b.action, save);
        if (!untouched || next.sequence == b.sequence || taken(next)) {
            continue;
        }
        replaced.append(next);
        if (b.action == HotkeyAction::SaveReplay) {
            save = next;
        }
    }
    return replaced;
}

void HotkeyManager::finishKeyUpdate()
{
    if (m_config && m_config->value(QStringLiteral("general"), QStringLiteral("keysVersion"), 2).toInt() < 2) {
        m_config->setValue(QStringLiteral("general"), QStringLiteral("keysVersion"), 2);
    }
}

bool HotkeyManager::isCustomized(HotkeyAction action) const
{
    return bindingSequence(action) != standardBinding(action).sequence;
}

bool HotkeyManager::resetBinding(HotkeyAction action)
{
    return applyBindings({standardBinding(action)});
}

void HotkeyManager::resetBindings()
{
    QList<HotkeyBinding> wanted;
    for (const HotkeyBinding& b : std::as_const(m_bindings)) {
        const HotkeyBinding standard = parseSequence(b.action, b.configKey, defaultSequence(b.action));
        if (b.sequence != standard.sequence) {
            wanted.append(standard);
        }
    }
    applyBindings(wanted);
}

QString HotkeyManager::rejectionReason(const HotkeyBinding& binding) const
{
#ifdef __linux__
    if (!m_linuxBackend || !binding.valid) {
        return {};
    }
    if (binding.isMouseButton) {
        return tr("Linux’ta fare tuşları kısayol olamıyor");
    }
    if (toXdgPreferredTrigger(binding).isEmpty()) {
        return tr("Bu tuş kısayol olamıyor");
    }
    const QString owner = m_linuxBackend->keyOwner(binding);
    if (owner == QStringLiteral("?")) {
        return tr("%1 başka bir uygulamada kullanılıyor").arg(formatDisplaySequence(binding));
    }
    if (!owner.isEmpty()) {
        return tr("%1 tuşunu %2 kullanıyor").arg(formatDisplaySequence(binding), owner);
    }
#else
    Q_UNUSED(binding);
#endif
    return {};
}

bool HotkeyManager::applyBindings(const QList<HotkeyBinding>& wanted)
{
    QList<HotkeyBinding> accepted;
    QString rejected;
    for (const HotkeyBinding& next : wanted) {
        const QString reason = rejectionReason(next);
        if (reason.isEmpty()) {
            accepted.append(next);
        } else if (rejected.isEmpty()) {
            rejected = reason;
        }
    }
    if (!rejected.isEmpty()) {
        emit bindingRejected(rejected);
    }
    if (accepted.isEmpty()) {
        cancelCapture();
        return false;
    }

    for (HotkeyBinding& b : m_bindings) {
        for (const HotkeyBinding& next : std::as_const(accepted)) {
            if (b.action == next.action) {
                b = next;
            }
        }
    }

    const bool wasCapturing = m_capturing;
    if (m_capturing) {
        m_capturing = false;
        m_capturePreview.clear();
        m_captureCooldownTimer.restart();
    }

    detectConflicts();
    finishKeyUpdate();
    if (m_config) {
        for (const HotkeyBinding& next : std::as_const(accepted)) {
            m_config->setValue(QStringLiteral("hotkeys"), next.configKey, next.sequence);
        }
    }

    if (m_nativeHooksEnabled) {
#ifdef __linux__
        if (m_linuxBackend) {
            QList<HotkeyAction> chosen;
            for (const HotkeyBinding& next : std::as_const(accepted)) {
                chosen.append(next.action);
            }
            m_linuxBackend->updateBindings(m_bindings, chosen);
        } else {
            registerNativeHotkeys();
        }
#else
        unregisterNativeHotkeys();
        registerNativeHotkeys();
#endif
    }

    if (wasCapturing) {
        emit captureStateChanged();
    }
    emit bindingsChanged();
    return rejected.isEmpty();
}

QString HotkeyManager::bindingSequence(HotkeyAction action) const
{
    for (const HotkeyBinding& b : m_bindings) {
        if (b.action == action) {
            return b.sequence;
        }
    }
    return {};
}

HotkeyManager::HotkeyBinding HotkeyManager::binding(HotkeyAction action) const
{
    for (const HotkeyBinding& b : m_bindings) {
        if (b.action == action) {
            return b;
        }
    }
    return {};
}

QList<HotkeyManager::HotkeyBinding> HotkeyManager::bindings() const
{
    return m_bindings;
}

QString HotkeyManager::displaySequence(const HotkeyBinding& binding) const
{
    const auto portal = m_portalTriggerDescriptions.constFind(binding.action);
    if (binding.conflicted || !usesPortalShortcuts() || portal == m_portalTriggerDescriptions.cend()) {
        return formatDisplaySequence(binding);
    }
    const HotkeyBinding parsed = parseSequence(binding.action, binding.configKey, *portal);
    return parsed.valid ? formatDisplaySequence(parsed) : *portal;
}

QString HotkeyManager::displaySequence(HotkeyAction action) const
{
    return displaySequence(binding(action));
}

QVariantList HotkeyManager::bindingsSummary() const
{
    QVariantList list;
    list.reserve(m_bindings.size());
    const bool portalActive = usesPortalShortcuts();
    for (const HotkeyBinding& b : m_bindings) {
        QVariantMap item;
        item.insert(QStringLiteral("action"), static_cast<int>(b.action));
        item.insert(QStringLiteral("key"), b.configKey);
        item.insert(QStringLiteral("label"), actionDisplayName(b.action));
        item.insert(QStringLiteral("sequence"), b.sequence);
        item.insert(QStringLiteral("displaySequence"), displaySequence(b));
        item.insert(QStringLiteral("conflicted"), b.conflicted);
        item.insert(QStringLiteral("customized"), canChangeKeys() && isCustomized(b.action));
        item.insert(QStringLiteral("standard"), formatDisplaySequence(standardBinding(b.action)));
        item.insert(QStringLiteral("isMouseButton"), b.isMouseButton);
        item.insert(QStringLiteral("portalManaged"), portalActive);
        list.append(item);
    }
    return list;
}

bool HotkeyManager::hasConflict(HotkeyAction action) const
{
    for (const HotkeyBinding& b : m_bindings) {
        if (b.action == action) {
            return b.conflicted;
        }
    }
    return false;
}

int HotkeyManager::conflictCount() const
{
    return m_conflictCount;
}

bool HotkeyManager::nativeRegistrationActive() const
{
    return m_nativeRegistered;
}

bool HotkeyManager::usesPortalShortcuts() const
{
#ifdef __linux__
    return m_linuxBackend && m_linuxBackend->isPortalActive();
#else
    return false;
#endif
}

bool HotkeyManager::canChangeKeys() const
{
#ifdef __linux__
    return !m_linuxBackend || m_linuxBackend->canChangeKeys();
#else
    return true;
#endif
}

bool HotkeyManager::openSystemShortcutConfig()
{
#ifdef __linux__
    return m_linuxBackend && m_linuxBackend->openConfigureDialog();
#else
    return false;
#endif
}

void HotkeyManager::applyPortalBindings(const QMap<HotkeyAction, QString>& portalBindings)
{
    bool changed = false;
    for (auto it = portalBindings.cbegin(); it != portalBindings.cend(); ++it) {
        const HotkeyAction action = it.key();
        const QString normalized = fromXdgTriggerDescription(it.value());
        if (!m_portalTriggerDescriptions.contains(action) || m_portalTriggerDescriptions.value(action) != normalized) {
            m_portalTriggerDescriptions.insert(action, normalized);
            changed = true;
        }

        for (HotkeyBinding& b : m_bindings) {
            if (b.action != action) {
                continue;
            }
            if (!normalized.isEmpty()) {
                const HotkeyBinding parsed = parseSequence(action, b.configKey, normalized);
                if (parsed.valid) {
                    if (b.sequence != parsed.sequence || b.isMouseButton || !b.nativeHotKeyRegistered || !b.valid) {
                        b = parsed;
                        b.nativeHotKeyRegistered = true;
                        changed = true;
                        if (m_config) {
                            m_config->setValue(QStringLiteral("hotkeys"), b.configKey, b.sequence);
                        }
                    }
                } else if (!b.nativeHotKeyRegistered) {
                    b.nativeHotKeyRegistered = true;
                    changed = true;
                }
            } else if (b.nativeHotKeyRegistered) {
                b.nativeHotKeyRegistered = false;
                changed = true;
            }
            break;
        }
    }

    if (changed) {
        detectConflicts();
        emit bindingsChanged();
    }

    // KDE keeps the keys itself, so the old defaults are replaced there too.
    QList<HotkeyBinding> replaced = canChangeKeys() ? replacedDefaults() : QList<HotkeyBinding>{};
    replaced.removeIf([this](const HotkeyBinding& next) { return !rejectionReason(next).isEmpty(); });
    finishKeyUpdate();
    if (!replaced.isEmpty()) {
        applyBindings(replaced);
    }
}

void HotkeyManager::beginCapture(HotkeyAction action)
{
    const bool stateChanged = !m_capturing || m_captureAction != action || !m_capturePreview.isEmpty();
    m_capturing = true;
    m_captureAction = action;
    m_capturePreview.clear();
    m_pressedRawVks.clear();

#ifdef _WIN32
    if (m_nativeHooksEnabled) {
        unregisterNativeHotkeys();
        registerNativeHotkeys();
    }
#endif

    if (stateChanged) {
        emit captureStateChanged();
    }
}

void HotkeyManager::cancelCapture()
{
    if (!m_capturing) {
        return;
    }

    m_capturing = false;
    m_capturePreview.clear();
    m_pressedRawVks.clear();

#ifdef _WIN32
    if (m_nativeHooksEnabled) {
        unregisterNativeHotkeys();
        registerNativeHotkeys();
    }
#endif

    emit captureStateChanged();
}

bool HotkeyManager::isCapturing() const
{
    return m_capturing;
}

HotkeyManager::HotkeyAction HotkeyManager::captureAction() const
{
    return m_captureAction;
}

QString HotkeyManager::capturePreview() const
{
    return m_capturePreview;
}

bool HotkeyManager::nativeCaptureSupported() const
{
#ifdef _WIN32
    return m_nativeHooksEnabled;
#else
    return false;
#endif
}

void HotkeyManager::updateCapturePreview()
{
#ifdef _WIN32
    if (!m_capturing) {
        return;
    }
    const QStringList mods = modifierTokens(currentWin32Modifiers());
    const QString next = mods.isEmpty() ? QString() : (mods.join(QLatin1Char('+')) + QStringLiteral("+..."));
    if (next != m_capturePreview) {
        m_capturePreview = next;
        emit captureStateChanged();
    }
#endif
}

#ifdef _WIN32
int toAsyncKeyStateVk(const HotkeyManager::HotkeyBinding& b)
{
    if (!b.isMouseButton) {
        return static_cast<int>(b.virtualKey);
    }
    if (b.virtualKey == kMouse3Code) {
        return VK_MBUTTON;
    }
    if (b.virtualKey == kMouse4Code) {
        return VK_XBUTTON1;
    }
    if (b.virtualKey == kMouse5Code) {
        return VK_XBUTTON2;
    }
    return 0;
}
#endif

void HotkeyManager::dispatchNativeAction(HotkeyAction action)
{
    const int idx = static_cast<int>(action);
    if (idx < 0 || idx >= static_cast<int>(m_lastActionTriggerMs.size())) {
        triggerAction(action);
        return;
    }
    if (!m_actionDebounceClock.isValid()) {
        m_actionDebounceClock.start();
    }
    const qint64 nowMs = m_actionDebounceClock.elapsed();
    if (nowMs - m_lastActionTriggerMs[static_cast<std::size_t>(idx)] < kNativeActionDedupeMs) {
        return;
    }
    m_lastActionTriggerMs[static_cast<std::size_t>(idx)] = nowMs;
    triggerAction(action);
}

void HotkeyManager::pollAsyncKeyStates()
{
#ifdef _WIN32
    if (!m_nativeRegistered || m_capturing) {
        return;
    }
    if (m_captureCooldownTimer.isValid() && m_captureCooldownTimer.elapsed() < kCaptureCooldownMs) {
        return;
    }

    const quint32 mods = currentWin32Modifiers();
    const int count = std::min<int>(static_cast<int>(m_bindings.size()), static_cast<int>(m_polledBindingDown.size()));
    for (int i = 0; i < count; ++i) {
        const HotkeyBinding& b = m_bindings.at(i);
        if (!b.valid || b.conflicted) {
            m_polledBindingDown[static_cast<std::size_t>(i)] = false;
            continue;
        }
        const int vk = toAsyncKeyStateVk(b);
        if (vk <= 0) {
            m_polledBindingDown[static_cast<std::size_t>(i)] = false;
            continue;
        }
        const bool isDown = (GetAsyncKeyState(vk) & 0x8000) != 0;
        const bool wasDown = m_polledBindingDown[static_cast<std::size_t>(i)];
        m_polledBindingDown[static_cast<std::size_t>(i)] = isDown;

        if (isDown && !wasDown && mods == b.modifiers) {
            dispatchNativeAction(b.action);
            break;
        }
    }
#endif
}

void HotkeyManager::triggerAction(HotkeyAction action)
{
    emit actionTriggered(action);
}

void HotkeyManager::registerNativeHotkeys()
{
#ifdef _WIN32
    if (m_nativeRegistered) {
        return;
    }

    const wchar_t* kClassName = L"FragmanRawInputSinkWnd";
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    HWND hwnd = CreateWindowExW(
        0,
        kClassName,
        L"FragmanInputSink",
        0,
        0, 0, 0, 0,
        HWND_MESSAGE,
        nullptr,
        wc.hInstance,
        nullptr);
    if (!hwnd) {
        return;
    }

    m_rawInputHwnd = reinterpret_cast<quintptr>(hwnd);
    m_rawMouseRegistered = false;
    m_rawKeyboardRegistered = false;
    m_pressedRawVks.clear();

    bool anyMouseBinding = m_capturing;
    bool anyRawKeyboardBinding = m_capturing;

    for (int i = 0; i < m_bindings.size(); ++i) {
        HotkeyBinding& b = m_bindings[i];
        b.nativeHotKeyRegistered = false;
        if (m_capturing || !b.valid || b.conflicted) {
            continue;
        }
        if (b.isMouseButton) {
            anyMouseBinding = true;
        } else {
            const BOOL ok = RegisterHotKey(hwnd, i + 1, toWin32Modifiers(b.modifiers), b.virtualKey);
            b.nativeHotKeyRegistered = (ok != FALSE);
            anyRawKeyboardBinding = true;
        }
    }

    std::array<RAWINPUTDEVICE, 2> rids{};
    UINT ridCount = 0;
    if (anyMouseBinding) {
        RAWINPUTDEVICE& mouseRid = rids[ridCount++];
        mouseRid.usUsagePage = 0x01;
        mouseRid.usUsage = 0x02;
        mouseRid.dwFlags = RIDEV_INPUTSINK;
        mouseRid.hwndTarget = hwnd;
    }
    if (anyRawKeyboardBinding) {
        RAWINPUTDEVICE& kbdRid = rids[ridCount++];
        kbdRid.usUsagePage = 0x01;
        kbdRid.usUsage = 0x06;
        kbdRid.dwFlags = RIDEV_INPUTSINK;
        kbdRid.hwndTarget = hwnd;
    }
    if (ridCount > 0 && RegisterRawInputDevices(rids.data(), ridCount, sizeof(RAWINPUTDEVICE)) != FALSE) {
        m_rawMouseRegistered = anyMouseBinding;
        m_rawKeyboardRegistered = anyRawKeyboardBinding;
    }

    if (QCoreApplication::instance()) {
        QCoreApplication::instance()->installNativeEventFilter(this);
    }
    m_nativeRegistered = true;

    const int count = std::min<int>(static_cast<int>(m_bindings.size()), static_cast<int>(m_polledBindingDown.size()));
    for (int i = 0; i < count; ++i) {
        const int vk = toAsyncKeyStateVk(m_bindings.at(i));
        m_polledBindingDown[static_cast<std::size_t>(i)] = (vk > 0) && ((GetAsyncKeyState(vk) & 0x8000) != 0);
    }
    if (!m_capturing) {
        if (!m_pollTimer) {
            m_pollTimer = new QTimer(this);
            m_pollTimer->setTimerType(Qt::CoarseTimer);
            connect(m_pollTimer, &QTimer::timeout, this, &HotkeyManager::pollAsyncKeyStates);
        }
        m_pollTimer->start(kAsyncKeyPollIntervalMs);
    } else if (m_pollTimer) {
        m_pollTimer->stop();
    }
#elif defined(__linux__)
    if (!m_linuxBackend) {
        m_linuxBackend = std::make_unique<LinuxHotkeyBackend>(this);
        connect(m_linuxBackend.get(), &LinuxHotkeyBackend::actionTriggered, this, [this](HotkeyAction action) {
            // The desktop keeps the keys that already belong to an action.
            if (m_capturing) {
                setBinding(m_captureAction, bindingSequence(action));
            } else {
                dispatchNativeAction(action);
            }
        });
        connect(m_linuxBackend.get(), &LinuxHotkeyBackend::portalBindingsSynced, this, [this](const QMap<HotkeyAction, QString>& bindings) {
            applyPortalBindings(bindings);
        });
        connect(m_linuxBackend.get(), &LinuxHotkeyBackend::portalStateChanged, this, [this](bool active) {
            m_nativeRegistered = active;
            if (!active) {
                m_portalTriggerDescriptions.clear();
            }
            emit bindingsChanged();
        });
    }
    m_nativeRegistered = m_linuxBackend->initialize(m_bindings);
#else
    m_nativeRegistered = false;
#endif
}

void HotkeyManager::unregisterNativeHotkeys()
{
    if (m_pollTimer) {
        m_pollTimer->stop();
    }
    m_polledBindingDown.fill(false);
#ifdef _WIN32
    if (QCoreApplication::instance()) {
        QCoreApplication::instance()->removeNativeEventFilter(this);
    }

    HWND hwnd = reinterpret_cast<HWND>(m_rawInputHwnd);
    if (hwnd) {
        for (int i = 0; i < m_bindings.size(); ++i) {
            if (m_bindings.at(i).nativeHotKeyRegistered) {
                UnregisterHotKey(hwnd, i + 1);
            }
            m_bindings[i].nativeHotKeyRegistered = false;
        }

        std::array<RAWINPUTDEVICE, 2> rids{};
        UINT ridCount = 0;
        if (m_rawMouseRegistered) {
            RAWINPUTDEVICE& mouseRid = rids[ridCount++];
            mouseRid.usUsagePage = 0x01;
            mouseRid.usUsage = 0x02;
            mouseRid.dwFlags = RIDEV_REMOVE;
            mouseRid.hwndTarget = nullptr;
        }
        if (m_rawKeyboardRegistered) {
            RAWINPUTDEVICE& kbdRid = rids[ridCount++];
            kbdRid.usUsagePage = 0x01;
            kbdRid.usUsage = 0x06;
            kbdRid.dwFlags = RIDEV_REMOVE;
            kbdRid.hwndTarget = nullptr;
        }
        if (ridCount > 0) {
            RegisterRawInputDevices(rids.data(), ridCount, sizeof(RAWINPUTDEVICE));
        }

        DestroyWindow(hwnd);
        m_rawInputHwnd = 0;
    }
    m_rawMouseRegistered = false;
    m_rawKeyboardRegistered = false;
    m_pressedRawVks.clear();
#elif defined(__linux__)
    if (m_linuxBackend) {
        const bool prevBlocked = m_linuxBackend->blockSignals(true);
        m_linuxBackend->shutdown();
        m_linuxBackend->blockSignals(prevBlocked);
    }
    m_portalTriggerDescriptions.clear();
    for (HotkeyBinding& b : m_bindings) {
        b.nativeHotKeyRegistered = false;
    }
#endif
    m_nativeRegistered = false;
}

bool HotkeyManager::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result)
{
    (void)result;
#ifdef _WIN32
    if (eventType != "windows_generic_MSG" && eventType != "windows_dispatcher_MSG") {
        return false;
    }
    const auto* msg = static_cast<const MSG*>(message);
    if (!msg) {
        return false;
    }

    if (msg->message == WM_HOTKEY && msg->hwnd == reinterpret_cast<HWND>(m_rawInputHwnd)) {
        if (m_capturing) {
            return true;
        }
        if (m_captureCooldownTimer.isValid() && m_captureCooldownTimer.elapsed() < kCaptureCooldownMs) {
            return true;
        }
        const int idx = static_cast<int>(msg->wParam) - 1;
        if (idx >= 0 && idx < m_bindings.size()) {
            dispatchNativeAction(m_bindings.at(idx).action);
            return true;
        }
    } else if (msg->message == WM_INPUT && msg->hwnd == reinterpret_cast<HWND>(m_rawInputHwnd)) {
        alignas(RAWINPUT) std::byte rawBuf[256]{};
        UINT dwSize = sizeof(rawBuf);
        const UINT copied = GetRawInputData(
            reinterpret_cast<HRAWINPUT>(msg->lParam),
            RID_INPUT,
            rawBuf,
            &dwSize,
            sizeof(RAWINPUTHEADER));
        if (copied == static_cast<UINT>(-1) || copied < sizeof(RAWINPUTHEADER)) {
            return false;
        }

        const auto* raw = reinterpret_cast<const RAWINPUT*>(rawBuf);
        const quint32 mods = currentWin32Modifiers();

        if (m_capturing) {
            DWORD fgPid = 0;
            HWND fgWnd = GetForegroundWindow();
            if (fgWnd) {
                GetWindowThreadProcessId(fgWnd, &fgPid);
            }
            if (fgPid != GetCurrentProcessId()) {
                cancelCapture();
                return false;
            }

            if (raw->header.dwType == RIM_TYPEKEYBOARD) {
                const RAWKEYBOARD& kb = raw->data.keyboard;
                const bool isBreak = (kb.Flags & RI_KEY_BREAK) != 0;
                if (isPureModifierVk(kb.VKey)) {
                    updateCapturePreview();
                    return false;
                }

                const quint32 vk = resolveRawKeyboardVk(kb);
                if (vk == 0) {
                    return false;
                }
                if (isBreak && vk != VK_SNAPSHOT) {
                    m_pressedRawVks.remove(vk);
                    return false;
                }
                if (isBreak && m_pressedRawVks.contains(vk)) {
                    m_pressedRawVks.remove(vk);
                    return false;
                }
                if (!isBreak && m_pressedRawVks.contains(vk)) {
                    return false;
                }

                if (vk == VK_ESCAPE && mods == ModNone) {
                    clearBinding(m_captureAction);
                    return false;
                }

                const QString seq = sequenceFromWin32Key(mods, vk, false);
                if (!seq.isEmpty()) {
                    if (!isBreak) {
                        m_pressedRawVks.insert(vk);
                    }
                    setBinding(m_captureAction, seq);
                }
                return false;
            }

            if (raw->header.dwType == RIM_TYPEMOUSE) {
                const USHORT flags = raw->data.mouse.usButtonFlags;
                quint32 mouseVk = 0;
                if (flags & RI_MOUSE_MIDDLE_BUTTON_DOWN) {
                    mouseVk = kMouse3Code;
                } else if (flags & RI_MOUSE_BUTTON_4_DOWN) {
                    mouseVk = kMouse4Code;
                } else if (flags & RI_MOUSE_BUTTON_5_DOWN) {
                    mouseVk = kMouse5Code;
                }
                if (mouseVk != 0) {
                    const QString seq = sequenceFromWin32Key(mods, mouseVk, true);
                    if (!seq.isEmpty()) {
                        setBinding(m_captureAction, seq);
                    }
                }
                return false;
            }
            return false;
        }

        const bool inCooldown =
            m_captureCooldownTimer.isValid() && m_captureCooldownTimer.elapsed() < kCaptureCooldownMs;

        if (raw->header.dwType == RIM_TYPEMOUSE) {
            if (inCooldown) {
                return false;
            }
            const USHORT flags = raw->data.mouse.usButtonFlags;
            quint32 mouseVk = 0;
            if (flags & RI_MOUSE_MIDDLE_BUTTON_DOWN) {
                mouseVk = kMouse3Code;
            } else if (flags & RI_MOUSE_BUTTON_4_DOWN) {
                mouseVk = kMouse4Code;
            } else if (flags & RI_MOUSE_BUTTON_5_DOWN) {
                mouseVk = kMouse5Code;
            }
            if (mouseVk == 0) {
                return false;
            }
            for (const HotkeyBinding& b : m_bindings) {
                if (b.valid && !b.conflicted && b.isMouseButton &&
                    b.virtualKey == mouseVk && b.modifiers == mods) {
                    dispatchNativeAction(b.action);
                    break;
                }
            }
            return false;
        }

        if (raw->header.dwType == RIM_TYPEKEYBOARD) {
            const RAWKEYBOARD& kb = raw->data.keyboard;
            const bool isBreak = (kb.Flags & RI_KEY_BREAK) != 0;
            const quint32 vk = resolveRawKeyboardVk(kb);
            if (vk == 0) {
                return false;
            }

            bool shouldTrigger = false;
            if (!isBreak) {
                shouldTrigger = !m_pressedRawVks.contains(vk);
                m_pressedRawVks.insert(vk);
            } else {
                const bool wasPressed = m_pressedRawVks.remove(vk);
                if (vk == VK_SNAPSHOT && !wasPressed) {
                    shouldTrigger = true;
                }
            }

            if (!shouldTrigger || inCooldown) {
                return false;
            }

            for (const HotkeyBinding& b : m_bindings) {
                if (b.valid && !b.conflicted && !b.isMouseButton &&
                    b.virtualKey == vk && b.modifiers == mods) {
                    dispatchNativeAction(b.action);
                    break;
                }
            }
        }
    }
#else
    (void)eventType;
    (void)message;
#endif
    return false;
}

}
