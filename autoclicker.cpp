#define NOMINMAX
#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr UINT WM_CAPTURE_KEY = WM_APP + 1;
constexpr int ID_MODE = 100;
constexpr int ID_TOGGLE = 101;
constexpr int ID_DELAY = 102;
constexpr int ID_REPETITIONS = 103;
constexpr int ID_AUTO_BUTTON = 104;
constexpr int ID_HOTKEY_LABEL = 105;
constexpr int ID_REBIND = 106;
constexpr int ID_MACROS = 107;
constexpr int ID_MACRO_NAME = 108;
constexpr int ID_ADD_BLOCK = 109;
constexpr int ID_ADD_CHILD = 110;
constexpr int ID_EDIT_BLOCK = 111;
constexpr int ID_REMOVE_BLOCK = 112;
constexpr int ID_MOVE_UP = 113;
constexpr int ID_MOVE_DOWN = 114;
constexpr int ID_NEW_MACRO = 115;
constexpr int ID_SAVE_MACRO = 116;
constexpr int ID_DELETE_MACRO = 117;
constexpr int ID_TEST_MACRO = 118;
constexpr int ID_STOP_MACRO = 119;
constexpr int ID_STATUS = 120;
constexpr int ID_POS = 121;
constexpr int ID_MACRO_SELECTOR = 122;
constexpr int ID_APPLY = 123;

struct Json {
    enum class Type { Null, Boolean, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0;
    std::wstring string;
    std::vector<Json> array;
    std::map<std::wstring, Json> object;

    static Json makeString(const std::wstring& value) {
        Json j; j.type = Type::String; j.string = value; return j;
    }
    static Json makeNumber(double value) {
        Json j; j.type = Type::Number; j.number = value; return j;
    }
    static Json makeArray() { Json j; j.type = Type::Array; return j; }
    static Json makeObject() { Json j; j.type = Type::Object; return j; }
    Json& operator[](const std::wstring& key) {
        if (type != Type::Object) { type = Type::Object; object.clear(); }
        return object[key];
    }
    const Json* get(const std::wstring& key) const {
        auto it = object.find(key);
        return it == object.end() ? nullptr : &it->second;
    }
    std::wstring asString(const std::wstring& fallback = L"") const {
        if (type == Type::String) return string;
        if (type == Type::Number) return std::to_wstring(static_cast<long long>(number));
        if (type == Type::Boolean) return boolean ? L"true" : L"false";
        return fallback;
    }
    int asInt(int fallback = 0) const {
        if (type == Type::Number) return static_cast<int>(number);
        if (type == Type::String) {
            try { return std::stoi(string); } catch (...) {}
        }
        return fallback;
    }
    bool isArray() const { return type == Type::Array; }
};

std::wstring utf8ToWide(const std::string& value) {
    if (value.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), &result[0], size);
    return result;
}

std::string wideToUtf8(const std::wstring& value) {
    if (value.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), &result[0], size, nullptr, nullptr);
    return result;
}

class JsonParser {
public:
    explicit JsonParser(const std::wstring& source) : source_(source) {}
    Json parse() {
        skip();
        Json value = parseValue();
        skip();
        if (position_ != source_.size()) throw std::runtime_error("Extra JSON data");
        return value;
    }
private:
    const std::wstring& source_;
    size_t position_ = 0;
    void skip() { while (position_ < source_.size() && iswspace(source_[position_])) ++position_; }
    bool take(wchar_t c) {
        skip();
        if (position_ < source_.size() && source_[position_] == c) { ++position_; return true; }
        return false;
    }
    void expect(wchar_t c) { if (!take(c)) throw std::runtime_error("Invalid JSON"); }
    std::wstring parseString() {
        expect(L'"');
        std::wstring result;
        while (position_ < source_.size()) {
            wchar_t c = source_[position_++];
            if (c == L'"') return result;
            if (c != L'\\') { result.push_back(c); continue; }
            if (position_ >= source_.size()) throw std::runtime_error("Invalid JSON escape");
            c = source_[position_++];
            switch (c) {
            case L'"': case L'\\': case L'/': result.push_back(c); break;
            case L'b': result.push_back(L'\b'); break;
            case L'f': result.push_back(L'\f'); break;
            case L'n': result.push_back(L'\n'); break;
            case L'r': result.push_back(L'\r'); break;
            case L't': result.push_back(L'\t'); break;
            case L'u': {
                if (position_ + 4 > source_.size()) throw std::runtime_error("Invalid JSON unicode");
                unsigned value = 0;
                for (int i = 0; i < 4; ++i) {
                    wchar_t h = source_[position_++];
                    value <<= 4;
                    if (h >= L'0' && h <= L'9') value |= h - L'0';
                    else if (h >= L'a' && h <= L'f') value |= h - L'a' + 10;
                    else if (h >= L'A' && h <= L'F') value |= h - L'A' + 10;
                    else throw std::runtime_error("Invalid JSON unicode");
                }
                result.push_back(static_cast<wchar_t>(value));
                break;
            }
            default: throw std::runtime_error("Invalid JSON escape");
            }
        }
        throw std::runtime_error("Unterminated JSON string");
    }
    Json parseValue() {
        skip();
        if (position_ >= source_.size()) throw std::runtime_error("Unexpected end of JSON");
        wchar_t c = source_[position_];
        if (c == L'"') return Json::makeString(parseString());
        if (c == L'{') {
            ++position_;
            Json value = Json::makeObject();
            skip();
            if (take(L'}')) return value;
            do {
                std::wstring key = parseString();
                expect(L':');
                value[key] = parseValue();
                skip();
            } while (take(L','));
            expect(L'}');
            return value;
        }
        if (c == L'[') {
            ++position_;
            Json value = Json::makeArray();
            skip();
            if (take(L']')) return value;
            do { value.array.push_back(parseValue()); skip(); } while (take(L','));
            expect(L']');
            return value;
        }
        if (source_.compare(position_, 4, L"true") == 0) {
            position_ += 4; Json value; value.type = Json::Type::Boolean; value.boolean = true; return value;
        }
        if (source_.compare(position_, 5, L"false") == 0) {
            position_ += 5; Json value; value.type = Json::Type::Boolean; return value;
        }
        if (source_.compare(position_, 4, L"null") == 0) { position_ += 4; return Json(); }
        size_t begin = position_;
        if (source_[position_] == L'-') ++position_;
        while (position_ < source_.size() && (iswdigit(source_[position_]) || source_[position_] == L'.' ||
               source_[position_] == L'e' || source_[position_] == L'E' || source_[position_] == L'+' ||
               source_[position_] == L'-')) ++position_;
        if (begin == position_) throw std::runtime_error("Invalid JSON value");
        Json value; value.type = Json::Type::Number;
        value.number = std::stod(source_.substr(begin, position_ - begin));
        return value;
    }
};

void appendJsonString(std::wstring& out, const std::wstring& value) {
    out.push_back(L'"');
    for (wchar_t c : value) {
        switch (c) {
        case L'"': out += L"\\\""; break;
        case L'\\': out += L"\\\\"; break;
        case L'\b': out += L"\\b"; break;
        case L'\f': out += L"\\f"; break;
        case L'\n': out += L"\\n"; break;
        case L'\r': out += L"\\r"; break;
        case L'\t': out += L"\\t"; break;
        default:
            if (c < 0x20) {
                wchar_t escaped[7];
                swprintf_s(escaped, L"\\u%04x", static_cast<unsigned>(c));
                out += escaped;
            } else out.push_back(c);
        }
    }
    out.push_back(L'"');
}

void writeJson(const Json& value, std::wstring& out, int depth = 0) {
    const std::wstring indent(depth * 4, L' ');
    switch (value.type) {
    case Json::Type::Null: out += L"null"; break;
    case Json::Type::Boolean: out += value.boolean ? L"true" : L"false"; break;
    case Json::Type::Number: out += std::to_wstring(static_cast<long long>(value.number)); break;
    case Json::Type::String: appendJsonString(out, value.string); break;
    case Json::Type::Array:
        out += L"[";
        for (size_t i = 0; i < value.array.size(); ++i) {
            if (i) out += L",";
            out += L"\n" + std::wstring((depth + 1) * 4, L' ');
            writeJson(value.array[i], out, depth + 1);
        }
        if (!value.array.empty()) out += L"\n" + indent;
        out += L"]";
        break;
    case Json::Type::Object:
        out += L"{";
        for (auto it = value.object.begin(); it != value.object.end(); ++it) {
            if (it != value.object.begin()) out += L",";
            out += L"\n" + std::wstring((depth + 1) * 4, L' ');
            appendJsonString(out, it->first);
            out += L": ";
            writeJson(it->second, out, depth + 1);
        }
        if (!value.object.empty()) out += L"\n" + indent;
        out += L"}";
        break;
    }
}

std::filesystem::path macrosPath() {
    const wchar_t* appData = _wgetenv(L"APPDATA");
    const wchar_t* userProfile = _wgetenv(L"USERPROFILE");
    std::filesystem::path directory = appData ? appData : (userProfile ? userProfile : L".");
    directory /= L"SmartAutoClicker";
    std::filesystem::create_directories(directory);
    return directory / L"macros.json";
}

std::vector<Json> loadMacros() {
    try {
        const auto path = macrosPath();
        std::ifstream file(path, std::ios::binary);
        if (!file) return {};
        std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        Json root = JsonParser(utf8ToWide(bytes)).parse();
        if (!root.isArray()) return {};
        return root.array;
    } catch (...) {
        return {};
    }
}

void saveMacros(const std::vector<Json>& macros) {
    Json root = Json::makeArray();
    root.array = macros;
    std::wstring text;
    writeJson(root, text);
    std::ofstream file(macrosPath(), std::ios::binary | std::ios::trunc);
    if (!file) throw std::runtime_error("Impossible d'ouvrir macros.json en écriture.");
    const std::string bytes = wideToUtf8(text);
    file.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!file) throw std::runtime_error("Échec de l'écriture de macros.json.");
}

enum Mode { MODE_AUTO, MODE_BURST, MODE_HOLD, MODE_MACRO };
const wchar_t* modeLabels[] = {
    L"Auto Clicker classique (continu)", L"Salve au clic",
    L"Maintien enfoncé", L"Macro personnalisée"
};
const wchar_t* commandLabels[] = {
    L"Appuyer sur touche du clavier", L"Appuyer sur touche de la souris",
    L"Déplacer la souris", L"Attendre (ms)", L"Répéter x fois",
    L"Répéter indéfiniment"
};
const wchar_t* commandNames[] = {L"keyboard", L"mouse", L"mousemove", L"delay", L"for", L"while"};

struct App;
App* g_app = nullptr;
HHOOK g_mouseHook = nullptr;
HHOOK g_keyboardHook = nullptr;

struct App {
    HWND window = nullptr;
    HWND mode = nullptr, toggle = nullptr, status = nullptr, delayEdit = nullptr;
    HWND repetitionEdit = nullptr, buttonCombo = nullptr, hotkeyLabel = nullptr;
    HWND macroSelector = nullptr, macroName = nullptr, macroList = nullptr;
    HWND positionLabel = nullptr, errorLabel = nullptr;
    HWND captureButton = nullptr;
    std::atomic<bool> alive{true}, active{false}, macroStop{false}, macroRunning{false};
    std::atomic<int> currentMode{MODE_BURST}, delayMs{1}, repetitions{50}, autoButton{0};
    std::atomic<bool> holding[2] = {false, false};
    std::atomic<bool> burstRunning[2] = {false, false};
    std::mutex macroMutex;
    std::vector<Json> macros;
    std::vector<Json> blocks;
    std::vector<std::vector<size_t>> visiblePaths;
    std::wstring hotkeyText = L"Caps Lock";
    UINT hotkeyVk = VK_CAPITAL, hotkeyModifiers = 0;
    bool capturingHotkey = false;

    void buildUi();
    void setMode(int value);
    void toggleActive();
    void refresh();
    void applySettings();
    void refreshMacroSelector(const std::wstring& select = L"");
    void selectMacro();
    void updateMacroList(int select = -1);
    void runMacroAsync(std::vector<Json> runBlocks, bool respectToggle);
    void runBlocks(const std::vector<Json>& runBlocks, bool respectToggle);
    void executeBlock(const Json& block, bool respectToggle);
    bool macroShouldContinue(bool respectToggle) const;
    void handleMouse(int button, bool pressed);
    void startCapture();
    void registerHotkeys();
    void setCapturedHotkey(UINT key, UINT modifiers);
    void saveCurrentMacro();
    void deleteCurrentMacro();
    void addOrEditBlock(bool edit, bool child);
    void removeBlock();
    void moveBlock(int direction);
    Json* selectedBlock();
    std::vector<Json>* selectedList();
};

int parseKey(std::wstring key) {
    std::transform(key.begin(), key.end(), key.begin(), towlower);
    static const std::map<std::wstring, int> names = {
        {L"space", VK_SPACE}, {L"enter", VK_RETURN}, {L"return", VK_RETURN},
        {L"esc", VK_ESCAPE}, {L"escape", VK_ESCAPE}, {L"tab", VK_TAB},
        {L"backspace", VK_BACK}, {L"delete", VK_DELETE}, {L"del", VK_DELETE},
        {L"up", VK_UP}, {L"down", VK_DOWN}, {L"left", VK_LEFT}, {L"right", VK_RIGHT},
        {L"caps lock", VK_CAPITAL}, {L"caps_lock", VK_CAPITAL},
        {L"shift", VK_SHIFT}, {L"ctrl", VK_CONTROL}, {L"control", VK_CONTROL},
        {L"alt", VK_MENU}
    };
    auto it = names.find(key);
    if (it != names.end()) return it->second;
    if (key.size() == 1 && key[0] >= L'a' && key[0] <= L'z') return towupper(key[0]);
    if (key.size() == 1 && key[0] >= L'0' && key[0] <= L'9') return key[0];
    if (key.size() >= 2 && key[0] == L'f') {
        try {
            int n = std::stoi(key.substr(1));
            if (n >= 1 && n <= 24) return VK_F1 + n - 1;
        } catch (...) {}
    }
    const size_t plus = key.find_last_of(L'+');
    if (plus != std::wstring::npos) return parseKey(key.substr(plus + 1));
    return 0;
}

std::wstring keyName(UINT key) {
    if (key == VK_CAPITAL) return L"Caps Lock";
    if (key == VK_SPACE) return L"Space";
    if (key == VK_RETURN) return L"Enter";
    if (key == VK_ESCAPE) return L"Esc";
    if (key >= 'A' && key <= 'Z') return std::wstring(1, static_cast<wchar_t>(key));
    if (key >= '0' && key <= '9') return std::wstring(1, static_cast<wchar_t>(key));
    if (key >= VK_F1 && key <= VK_F24) return L"F" + std::to_wstring(key - VK_F1 + 1);
    wchar_t buffer[64] = {};
    UINT scan = MapVirtualKeyW(key, MAPVK_VK_TO_VSC) << 16;
    GetKeyNameTextW(static_cast<LONG>(scan), buffer, 64);
    return buffer[0] ? buffer : L"Unknown";
}

void sendMouseClick(int button) {
    INPUT input[2] = {};
    input[0].type = input[1].type = INPUT_MOUSE;
    input[0].mi.dwFlags = button == 0 ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_RIGHTDOWN;
    input[1].mi.dwFlags = button == 0 ? MOUSEEVENTF_LEFTUP : MOUSEEVENTF_RIGHTUP;
    SendInput(2, input, sizeof(INPUT));
}

void sendKeyboardKey(const std::wstring& value) {
    std::vector<int> keys;
    size_t start = 0;
    while (start <= value.size()) {
        const size_t plus = value.find(L'+', start);
        const std::wstring part = value.substr(start, plus == std::wstring::npos ? plus : plus - start);
        if (!part.empty()) keys.push_back(parseKey(part));
        if (plus == std::wstring::npos) break;
        start = plus + 1;
    }
    if (keys.empty()) return;
    if (std::find(keys.begin(), keys.end(), 0) != keys.end()) return;
    const int key = keys.back();
    if (!key) return;
    std::vector<INPUT> input;
    for (size_t i = 0; i + 1 < keys.size(); ++i) {
        INPUT down = {};
        down.type = INPUT_KEYBOARD;
        down.ki.wVk = static_cast<WORD>(keys[i]);
        input.push_back(down);
    }
    INPUT down = {};
    down.type = INPUT_KEYBOARD;
    down.ki.wVk = static_cast<WORD>(key);
    input.push_back(down);
    INPUT up = {};
    up.type = INPUT_KEYBOARD;
    up.ki.wVk = static_cast<WORD>(key);
    up.ki.dwFlags = KEYEVENTF_KEYUP;
    input.push_back(up);
    for (size_t i = keys.size() - 1; i > 0; --i) {
        INPUT modifierUp = {};
        modifierUp.type = INPUT_KEYBOARD;
        modifierUp.ki.wVk = static_cast<WORD>(keys[i - 1]);
        modifierUp.ki.dwFlags = KEYEVENTF_KEYUP;
        input.push_back(modifierUp);
    }
    SendInput(static_cast<UINT>(input.size()), input.data(), sizeof(INPUT));
}

Json makeBlock(const std::wstring& command, const Json& value) {
    Json block = Json::makeObject();
    block[L"command"] = Json::makeString(command);
    block[L"value"] = value;
    return block;
}

std::wstring blockDescription(const Json& block) {
    const Json* command = block.get(L"command");
    const Json* value = block.get(L"value");
    if (!command) return L"Bloc invalide";
    const std::wstring cmd = command->asString();
    if (cmd == L"keyboard") return L"Touche clavier — " + (value ? value->asString() : L"");
    if (cmd == L"mouse") return std::wstring(L"Clic souris — ") +
        (value && value->asString() == L"left" ? L"Gauche" : L"Droite");
    if (cmd == L"mousemove" && value) {
        const Json* x = value->get(L"x"); const Json* y = value->get(L"y");
        return L"Déplacer souris — " + (x ? x->asString(std::to_wstring(x->asInt())) : L"0") +
            L", " + (y ? y->asString(std::to_wstring(y->asInt())) : L"0");
    }
    if (cmd == L"delay") return L"Attendre — " + (value ? value->asString() : L"0") + L" ms";
    if (cmd == L"for" && value) {
        const Json* count = value->get(L"count");
        return L"Répéter — " + std::to_wstring(count ? count->asInt(1) : 1) + L" fois";
    }
    if (cmd == L"while" && value) {
        const Json* condition = value->get(L"condition");
        const Json* key = value->get(L"key");
        return condition && condition->asString() == L"key_held"
            ? L"Tant que touche maintenue — " + (key ? key->asString() : L"?")
            : L"Répéter indéfiniment";
    }
    return L"Bloc inconnu";
}

void addControl(HWND parent, const wchar_t* cls, const wchar_t* text, DWORD style,
                int id, int x, int y, int width, int height) {
    HWND control = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style,
        x, y, width, height, parent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
        GetModuleHandleW(nullptr), nullptr);
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
}

std::wstring controlText(HWND control) {
    int length = GetWindowTextLengthW(control);
    std::wstring text(length + 1, L'\0');
    if (length) GetWindowTextW(control, &text[0], length + 1);
    text.resize(length);
    return text;
}

void App::buildUi() {
    addControl(window, L"STATIC", L"Mode", 0, 0, 20, 16, 110, 22);
    mode = CreateWindowExW(0, WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
        20, 38, 560, 180, window, reinterpret_cast<HMENU>(ID_MODE), GetModuleHandleW(nullptr), nullptr);
    for (auto label : modeLabels) SendMessageW(mode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    SendMessageW(mode, CB_SETCURSEL, MODE_BURST, 0);
    addControl(window, L"BUTTON", L"Activer / Désactiver", BS_PUSHBUTTON, ID_TOGGLE, 20, 74, 560, 34);
    status = CreateWindowExW(0, L"STATIC", L"État : Désactivé", WS_CHILD | WS_VISIBLE,
        20, 116, 560, 24, window, reinterpret_cast<HMENU>(ID_STATUS), GetModuleHandleW(nullptr), nullptr);
    addControl(window, L"STATIC", L"Délai entre les clics (ms)", 0, 0, 20, 148, 185, 22);
    delayEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"1", WS_CHILD | WS_VISIBLE | ES_NUMBER,
        210, 146, 80, 24, window, reinterpret_cast<HMENU>(ID_DELAY), GetModuleHandleW(nullptr), nullptr);
    addControl(window, L"STATIC", L"Clics par salve", 0, 0, 310, 148, 110, 22);
    repetitionEdit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"50", WS_CHILD | WS_VISIBLE | ES_NUMBER,
        430, 146, 80, 24, window, reinterpret_cast<HMENU>(ID_REPETITIONS), GetModuleHandleW(nullptr), nullptr);
    addControl(window, L"STATIC", L"Bouton du mode continu", 0, 0, 20, 180, 185, 22);
    buttonCombo = CreateWindowExW(0, WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
        210, 178, 180, 100, window, reinterpret_cast<HMENU>(ID_AUTO_BUTTON), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(buttonCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Clic gauche"));
    SendMessageW(buttonCombo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Clic droit"));
    SendMessageW(buttonCombo, CB_SETCURSEL, 0, 0);
    addControl(window, L"BUTTON", L"Appliquer", BS_PUSHBUTTON, ID_APPLY, 410, 176, 100, 28);
    addControl(window, L"STATIC", L"Raccourci d'activation", 0, 0, 20, 218, 180, 22);
    hotkeyLabel = CreateWindowExW(WS_EX_CLIENTEDGE, L"STATIC", hotkeyText.c_str(),
        WS_CHILD | WS_VISIBLE | SS_CENTER, 210, 214, 180, 26, window,
        reinterpret_cast<HMENU>(ID_HOTKEY_LABEL), GetModuleHandleW(nullptr), nullptr);
    addControl(window, L"BUTTON", L"Changer", BS_PUSHBUTTON, ID_REBIND, 410, 212, 100, 28);
    addControl(window, L"STATIC", L"Macro", 0, 0, 20, 254, 100, 22);
    macroSelector = CreateWindowExW(0, WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
        90, 252, 420, 180, window, reinterpret_cast<HMENU>(ID_MACRO_SELECTOR), GetModuleHandleW(nullptr), nullptr);
    macroName = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        20, 288, 560, 25, window, reinterpret_cast<HMENU>(ID_MACRO_NAME), GetModuleHandleW(nullptr), nullptr);
    macroList = CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"", WS_CHILD | WS_VISIBLE |
        LBS_NOTIFY | WS_VSCROLL | LBS_NOINTEGRALHEIGHT, 20, 322, 560, 190, window,
        reinterpret_cast<HMENU>(ID_MACROS), GetModuleHandleW(nullptr), nullptr);
    addControl(window, L"BUTTON", L"+ Ajouter bloc", BS_PUSHBUTTON, ID_ADD_BLOCK, 20, 520, 108, 30);
    addControl(window, L"BUTTON", L"+ Dans boucle", BS_PUSHBUTTON, ID_ADD_CHILD, 134, 520, 108, 30);
    addControl(window, L"BUTTON", L"Modifier", BS_PUSHBUTTON, ID_EDIT_BLOCK, 248, 520, 90, 30);
    addControl(window, L"BUTTON", L"Supprimer", BS_PUSHBUTTON, ID_REMOVE_BLOCK, 344, 520, 90, 30);
    addControl(window, L"BUTTON", L"▲", BS_PUSHBUTTON, ID_MOVE_UP, 440, 520, 44, 30);
    addControl(window, L"BUTTON", L"▼", BS_PUSHBUTTON, ID_MOVE_DOWN, 488, 520, 44, 30);
    addControl(window, L"BUTTON", L"Nouvelle", BS_PUSHBUTTON, ID_NEW_MACRO, 20, 558, 88, 30);
    addControl(window, L"BUTTON", L"Enregistrer", BS_PUSHBUTTON, ID_SAVE_MACRO, 114, 558, 100, 30);
    addControl(window, L"BUTTON", L"Supprimer macro", BS_PUSHBUTTON, ID_DELETE_MACRO, 220, 558, 125, 30);
    addControl(window, L"BUTTON", L"Tester", BS_PUSHBUTTON, ID_TEST_MACRO, 351, 558, 75, 30);
    addControl(window, L"BUTTON", L"Arrêter", BS_PUSHBUTTON, ID_STOP_MACRO, 432, 558, 75, 30);
    errorLabel = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
        20, 596, 560, 25, window, nullptr, GetModuleHandleW(nullptr), nullptr);
    positionLabel = CreateWindowExW(0, L"STATIC", L"Position souris : -, -", WS_CHILD | WS_VISIBLE,
        20, 626, 560, 24, window, reinterpret_cast<HMENU>(ID_POS), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(macroSelector, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"+ Nouvelle macro"));
    macros = loadMacros();
    refreshMacroSelector();
    registerHotkeys();
    refresh();
}

void App::registerHotkeys() {
    UnregisterHotKey(window, 1);
    UnregisterHotKey(window, 2);
    if (!RegisterHotKey(window, 1, hotkeyModifiers | MOD_NOREPEAT, hotkeyVk)) {
        SetWindowTextW(errorLabel, L"Impossible d'enregistrer ce raccourci clavier.");
    }
    if (!RegisterHotKey(window, 2, MOD_ALT | MOD_NOREPEAT, VK_CAPITAL)) {
        SetWindowTextW(errorLabel, L"Le raccourci Alt+Caps Lock est déjà utilisé.");
    }
}

void App::setCapturedHotkey(UINT key, UINT modifiers) {
    hotkeyVk = key;
    hotkeyModifiers = modifiers;
    hotkeyText.clear();
    if (modifiers & MOD_CONTROL) hotkeyText += L"Ctrl+";
    if (modifiers & MOD_ALT) hotkeyText += L"Alt+";
    if (modifiers & MOD_SHIFT) hotkeyText += L"Shift+";
    if (modifiers & MOD_WIN) hotkeyText += L"Win+";
    hotkeyText += keyName(key);
    SetWindowTextW(hotkeyLabel, hotkeyText.c_str());
    SetWindowTextW(captureButton, L"Changer");
    capturingHotkey = false;
    registerHotkeys();
}

void App::startCapture() {
    capturingHotkey = true;
    SetWindowTextW(captureButton, L"Appuie sur une touche...");
    SetWindowTextW(errorLabel, L"Appuie sur la touche à utiliser comme raccourci.");
}

void App::setMode(int value) {
    const int old = currentMode.exchange(value);
    if (old == MODE_MACRO && value != MODE_MACRO) macroStop = true;
    holding[0] = false; holding[1] = false;
    SendMessageW(mode, CB_SETCURSEL, value, 0);
    refresh();
}

void App::toggleActive() {
    if (currentMode == MODE_MACRO) {
        if (macroRunning) macroStop = true;
        else {
            std::lock_guard<std::mutex> guard(macroMutex);
            runMacroAsync(blocks, false);
        }
    } else {
        active = !active.load();
        if (!active) { holding[0] = false; holding[1] = false; }
    }
    refresh();
}

void App::applySettings() {
    try {
        int value = std::stoi(controlText(delayEdit));
        delayMs = std::max(0, value);
        int count = std::stoi(controlText(repetitionEdit));
        repetitions = std::max(1, count);
        autoButton = static_cast<int>(SendMessageW(buttonCombo, CB_GETCURSEL, 0, 0));
        SetWindowTextW(errorLabel, L"");
    } catch (...) {
        SetWindowTextW(errorLabel, L"Le délai et le nombre de clics doivent être des nombres entiers.");
    }
}

void App::refresh() {
    const int selectedMode = currentMode;
    SendMessageW(mode, CB_SETCURSEL, selectedMode, 0);
    if (selectedMode == MODE_MACRO) {
        SetWindowTextW(toggle, macroRunning ? L"Arrêter la macro" : L"Démarrer la macro");
        SetWindowTextW(status, macroRunning ? L"État : Macro en cours" : L"État : Macro arrêtée");
    } else {
        SetWindowTextW(toggle, active ? L"Désactiver" : L"Activer");
        SetWindowTextW(status, active ? L"État : Activé" : L"État : Désactivé");
    }
    POINT point;
    if (GetCursorPos(&point)) {
        std::wstring pos = L"Position souris : " + std::to_wstring(point.x) + L", " + std::to_wstring(point.y);
        SetWindowTextW(positionLabel, pos.c_str());
    }
}

void App::refreshMacroSelector(const std::wstring& select) {
    SendMessageW(macroSelector, CB_RESETCONTENT, 0, 0);
    int selected = -1;
    for (size_t i = 0; i < macros.size(); ++i) {
        const Json* name = macros[i].get(L"name");
        const std::wstring label = name ? name->asString() : L"(sans nom)";
        SendMessageW(macroSelector, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        if (!select.empty() && select == label) selected = static_cast<int>(i);
    }
    SendMessageW(macroSelector, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"+ Nouvelle macro"));
    SendMessageW(macroSelector, CB_SETCURSEL, selected >= 0 ? selected : static_cast<int>(macros.size()), 0);
}

void App::selectMacro() {
    int selected = static_cast<int>(SendMessageW(macroSelector, CB_GETCURSEL, 0, 0));
    if (selected < 0 || selected >= static_cast<int>(macros.size())) {
        blocks.clear();
        SetWindowTextW(macroName, L"");
        updateMacroList();
        return;
    }
    const Json* name = macros[selected].get(L"name");
    SetWindowTextW(macroName, name ? name->asString().c_str() : L"");
    const Json* items = macros[selected].get(L"macros");
    blocks = items && items->isArray() ? items->array : std::vector<Json>{};
    updateMacroList();
}

void flattenBlocks(const std::vector<Json>& blocks, std::vector<std::vector<size_t>>& paths,
                   HWND list, const std::vector<size_t>& prefix = {}, int depth = 0) {
    for (size_t i = 0; i < blocks.size(); ++i) {
        std::vector<size_t> path = prefix;
        path.push_back(i);
        paths.push_back(path);
        std::wstring line(depth * 2, L' ');
        line += std::to_wstring(i + 1) + L". " + blockDescription(blocks[i]);
        SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(line.c_str()));
        const Json* command = blocks[i].get(L"command");
        const Json* value = blocks[i].get(L"value");
        const Json* nested = value ? value->get(L"blocks") : nullptr;
        if (command && (command->asString() == L"for" || command->asString() == L"while") &&
            nested && nested->isArray()) {
            flattenBlocks(nested->array, paths, list, path, depth + 1);
        }
    }
}

void App::updateMacroList(int select) {
    SendMessageW(macroList, LB_RESETCONTENT, 0, 0);
    visiblePaths.clear();
    flattenBlocks(blocks, visiblePaths, macroList);
    if (select >= 0 && select < static_cast<int>(visiblePaths.size()))
        SendMessageW(macroList, LB_SETCURSEL, select, 0);
}

std::vector<Json>* App::selectedList() {
    int selected = static_cast<int>(SendMessageW(macroList, LB_GETCURSEL, 0, 0));
    if (selected < 0 || selected >= static_cast<int>(visiblePaths.size())) return nullptr;
    const auto& path = visiblePaths[selected];
    std::vector<Json>* list = &blocks;
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        Json* value = &(*list)[path[i]];
        const Json* nested = value->get(L"value");
        if (!nested || !nested->isArray()) return nullptr;
        list = &value->object[L"value"].object[L"blocks"].array;
    }
    return list;
}

Json* App::selectedBlock() {
    int selected = static_cast<int>(SendMessageW(macroList, LB_GETCURSEL, 0, 0));
    if (selected < 0 || selected >= static_cast<int>(visiblePaths.size())) return nullptr;
    const auto& path = visiblePaths[selected];
    std::vector<Json>* list = &blocks;
    for (size_t i = 0; i + 1 < path.size(); ++i) {
        Json& value = (*list)[path[i]];
        list = &value.object[L"value"].object[L"blocks"].array;
    }
    return &(*list)[path.back()];
}

struct BlockPrompt {
    HWND parent = nullptr, window = nullptr, type = nullptr, value = nullptr;
    HWND count = nullptr, condition = nullptr, key = nullptr, error = nullptr;
    bool done = false, accepted = false;
    Json result;
    Json existing;
    bool editing = false;
};
LRESULT CALLBACK promptProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    BlockPrompt* p = reinterpret_cast<BlockPrompt*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        p = static_cast<BlockPrompt*>(create->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(p));
    }
    if (!p) return DefWindowProcW(hwnd, message, wParam, lParam);
    if (message == WM_CREATE) {
        addControl(hwnd, L"STATIC", L"Type d'action", 0, 0, 16, 14, 150, 22);
        p->type = CreateWindowExW(0, WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
            16, 36, 410, 160, hwnd, reinterpret_cast<HMENU>(1), GetModuleHandleW(nullptr), nullptr);
        for (auto label : commandLabels) SendMessageW(p->type, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
        addControl(hwnd, L"STATIC", L"Valeur (touche, bouton left/right, coordonnées X,Y ou délai)", 0, 0, 16, 72, 420, 22);
        p->value = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            16, 94, 410, 25, hwnd, reinterpret_cast<HMENU>(2), GetModuleHandleW(nullptr), nullptr);
        addControl(hwnd, L"STATIC", L"Nombre d'itérations (boucle Pour)", 0, 0, 16, 128, 300, 22);
        p->count = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"5", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            16, 150, 110, 25, hwnd, reinterpret_cast<HMENU>(3), GetModuleHandleW(nullptr), nullptr);
        addControl(hwnd, L"STATIC", L"Condition de boucle Tant que", 0, 0, 16, 184, 240, 22);
        p->condition = CreateWindowExW(0, WC_COMBOBOXW, L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
            16, 206, 240, 100, hwnd, reinterpret_cast<HMENU>(4), GetModuleHandleW(nullptr), nullptr);
        SendMessageW(p->condition, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Toujours (jusqu'à arrêt)"));
        SendMessageW(p->condition, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Tant qu'une touche est maintenue"));
        SendMessageW(p->condition, CB_SETCURSEL, 0, 0);
        addControl(hwnd, L"STATIC", L"Touche à surveiller", 0, 0, 278, 184, 150, 22);
        p->key = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
            278, 206, 148, 25, hwnd, reinterpret_cast<HMENU>(5), GetModuleHandleW(nullptr), nullptr);
        p->error = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
            16, 248, 410, 26, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
        addControl(hwnd, L"BUTTON", L"Annuler", BS_PUSHBUTTON, IDCANCEL, 250, 286, 84, 30);
        addControl(hwnd, L"BUTTON", p->editing ? L"Modifier" : L"Ajouter", BS_DEFPUSHBUTTON, IDOK, 342, 286, 84, 30);
        if (p->editing) {
            const Json* command = p->existing.get(L"command");
            const Json* value = p->existing.get(L"value");
            int selected = 0;
            for (int i = 0; i < 6; ++i) if (command && command->asString() == commandNames[i]) selected = i;
            SendMessageW(p->type, CB_SETCURSEL, selected, 0);
            if (selected == 0 || selected == 1 || selected == 3) {
                SetWindowTextW(p->value, value ? value->asString().c_str() : L"");
            } else if (selected == 2 && value) {
                const Json* x = value->get(L"x"); const Json* y = value->get(L"y");
                std::wstring coords = (x ? x->asString(std::to_wstring(x->asInt())) : L"0") +
                    L"," + (y ? y->asString(std::to_wstring(y->asInt())) : L"0");
                SetWindowTextW(p->value, coords.c_str());
            }
            if (selected == 4 && value) {
                const Json* count = value->get(L"count");
                if (count) SetWindowTextW(p->count, std::to_wstring(count->asInt(5)).c_str());
            }
            if (selected == 5 && value) {
                const Json* condition = value->get(L"condition");
                const Json* key = value->get(L"key");
                if (condition && condition->asString() == L"key_held") {
                    SendMessageW(p->condition, CB_SETCURSEL, 1, 0);
                    SetWindowTextW(p->key, key ? key->asString().c_str() : L"");
                }
            }
        } else SendMessageW(p->type, CB_SETCURSEL, 0, 0);
        return 0;
    }
    if (message == WM_COMMAND) {
        if (LOWORD(wParam) == IDCANCEL) {
            p->done = true; DestroyWindow(hwnd); return 0;
        }
        if (LOWORD(wParam) == IDOK) {
            int selected = static_cast<int>(SendMessageW(p->type, CB_GETCURSEL, 0, 0));
            std::wstring val = controlText(p->value);
            Json value;
            if (selected == 0) {
                if (val.empty()) { SetWindowTextW(p->error, L"Indique une touche."); return 0; }
                value = Json::makeString(val);
            } else if (selected == 1) {
                if (val.empty()) val = L"left";
                std::transform(val.begin(), val.end(), val.begin(), towlower);
                if (val != L"left" && val != L"right") { SetWindowTextW(p->error, L"Utilise left ou right."); return 0; }
                value = Json::makeString(val);
            } else if (selected == 2) {
                size_t comma = val.find(L',');
                if (comma == std::wstring::npos) { SetWindowTextW(p->error, L"Entre les coordonnées sous la forme X,Y."); return 0; }
                try {
                    value = Json::makeObject();
                    value[L"x"] = Json::makeNumber(std::stoi(val.substr(0, comma)));
                    value[L"y"] = Json::makeNumber(std::stoi(val.substr(comma + 1)));
                } catch (...) { SetWindowTextW(p->error, L"Coordonnées invalides."); return 0; }
            } else if (selected == 3) {
                try {
                    int ms = std::stoi(val);
                    if (ms < 0) throw std::runtime_error("negative");
                    value = Json::makeString(std::to_wstring(ms));
                } catch (...) { SetWindowTextW(p->error, L"Durée invalide."); return 0; }
            } else if (selected == 4) {
                try {
                    int count = std::stoi(controlText(p->count));
                    if (count < 1) throw std::runtime_error("invalid");
                    value = Json::makeObject();
                    value[L"count"] = Json::makeNumber(count);
                    const Json* oldValue = p->existing.get(L"value");
                    const Json* oldBlocks = oldValue ? oldValue->get(L"blocks") : nullptr;
                    value[L"blocks"] = oldBlocks && oldBlocks->isArray() ? *oldBlocks : Json::makeArray();
                } catch (...) { SetWindowTextW(p->error, L"Le nombre d'itérations doit être positif."); return 0; }
            } else {
                value = Json::makeObject();
                const bool keyHeld = SendMessageW(p->condition, CB_GETCURSEL, 0, 0) == 1;
                const std::wstring key = controlText(p->key);
                if (keyHeld && key.empty()) { SetWindowTextW(p->error, L"Indique une touche à surveiller."); return 0; }
                value[L"condition"] = Json::makeString(keyHeld ? L"key_held" : L"always");
                if (keyHeld) value[L"key"] = Json::makeString(key);
                const Json* oldValue = p->existing.get(L"value");
                const Json* oldBlocks = oldValue ? oldValue->get(L"blocks") : nullptr;
                value[L"blocks"] = oldBlocks && oldBlocks->isArray() ? *oldBlocks : Json::makeArray();
            }
            p->result = makeBlock(commandNames[selected], value);
            p->accepted = true; p->done = true; DestroyWindow(hwnd); return 0;
        }
    }
    if (message == WM_CLOSE) { p->done = true; DestroyWindow(hwnd); return 0; }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

bool promptBlock(HWND parent, bool editing, const Json& existing, Json& result) {
    static bool registered = false;
    if (!registered) {
        WNDCLASSW cls = {};
        cls.lpfnWndProc = promptProc;
        cls.hInstance = GetModuleHandleW(nullptr);
        cls.lpszClassName = L"AutoClickerBlockPrompt";
        cls.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        cls.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        RegisterClassW(&cls);
        registered = true;
    }
    BlockPrompt prompt;
    prompt.parent = parent; prompt.editing = editing; prompt.existing = existing;
    EnableWindow(parent, FALSE);
    HWND dialog = CreateWindowExW(WS_EX_DLGMODALFRAME, L"AutoClickerBlockPrompt",
        editing ? L"Modifier le bloc" : L"Ajouter un bloc",
        WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, 462, 370,
        parent, nullptr, GetModuleHandleW(nullptr), &prompt);
    prompt.window = dialog;
    if (dialog) {
        RECT r; GetWindowRect(parent, &r);
        SetWindowPos(dialog, nullptr, r.left + 40, r.top + 60, 462, 370, SWP_NOZORDER);
        ShowWindow(dialog, SW_SHOW);
        MSG msg;
        while (!prompt.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
            if (!IsDialogMessageW(dialog, &msg)) { TranslateMessage(&msg); DispatchMessageW(&msg); }
        }
    }
    EnableWindow(parent, TRUE);
    SetForegroundWindow(parent);
    if (prompt.accepted) result = prompt.result;
    return prompt.accepted;
}

void App::addOrEditBlock(bool edit, bool child) {
    Json* existing = edit || child ? selectedBlock() : nullptr;
    if ((edit || child) && !existing) {
        SetWindowTextW(errorLabel, L"Sélectionne d'abord un bloc.");
        return;
    }
    if (child) {
        const Json* cmd = existing->get(L"command");
        if (!cmd || (cmd->asString() != L"for" && cmd->asString() != L"while")) {
            SetWindowTextW(errorLabel, L"Sélectionne une boucle pour y ajouter un bloc.");
            return;
        }
    }
    Json newBlock;
    if (!promptBlock(window, edit, existing ? *existing : Json(), newBlock)) return;
    if (edit) {
        *existing = newBlock;
    } else if (child) {
        Json& value = existing->object[L"value"];
        if (!value.get(L"blocks") || !value.get(L"blocks")->isArray())
            value[L"blocks"] = Json::makeArray();
        value.object[L"blocks"].array.push_back(newBlock);
    } else blocks.push_back(newBlock);
    updateMacroList();
    SetWindowTextW(errorLabel, L"");
}

void App::removeBlock() {
    std::vector<Json>* list = selectedList();
    const int selected = static_cast<int>(SendMessageW(macroList, LB_GETCURSEL, 0, 0));
    if (!list || selected < 0) return;
    const auto& path = visiblePaths[selected];
    list->erase(list->begin() + path.back());
    updateMacroList();
}

void App::moveBlock(int direction) {
    std::vector<Json>* list = selectedList();
    const int selected = static_cast<int>(SendMessageW(macroList, LB_GETCURSEL, 0, 0));
    if (!list || selected < 0) return;
    const auto& path = visiblePaths[selected];
    int next = static_cast<int>(path.back()) + direction;
    if (next < 0 || next >= static_cast<int>(list->size())) return;
    std::swap((*list)[path.back()], (*list)[next]);
    updateMacroList(selected + direction);
}

void App::saveCurrentMacro() {
    std::wstring name = controlText(macroName);
    const size_t first = name.find_first_not_of(L" \t\r\n");
    const size_t last = name.find_last_not_of(L" \t\r\n");
    name = first == std::wstring::npos ? L"" : name.substr(first, last - first + 1);
    if (name.empty()) { SetWindowTextW(errorLabel, L"Nom de macro requis."); return; }
    if (blocks.empty()) { SetWindowTextW(errorLabel, L"Ajoute au moins un bloc."); return; }
    bool found = false;
    for (auto& macro : macros) {
        Json* existingName = &macro.object[L"name"];
        if (existingName->asString() == name) {
            macro[L"macros"] = Json::makeArray();
            macro.object[L"macros"].array = blocks;
            found = true; break;
        }
    }
    if (!found) {
        Json macro = Json::makeObject();
        macro[L"name"] = Json::makeString(name);
        macro[L"macros"] = Json::makeArray();
        macro.object[L"macros"].array = blocks;
        macros.push_back(macro);
    }
    try {
        saveMacros(macros);
        refreshMacroSelector(name);
        SetWindowTextW(errorLabel, L"Macro enregistrée.");
    } catch (const std::exception& e) {
        SetWindowTextW(errorLabel, utf8ToWide(e.what()).c_str());
    }
}

void App::deleteCurrentMacro() {
    std::wstring name = controlText(macroName);
    if (MessageBoxW(window, (L"Supprimer la macro « " + name + L" » ?").c_str(),
        L"Supprimer la macro", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    macros.erase(std::remove_if(macros.begin(), macros.end(), [&](const Json& macro) {
        const Json* itemName = macro.get(L"name");
        return itemName && itemName->asString() == name;
    }), macros.end());
    try {
        saveMacros(macros);
        blocks.clear(); SetWindowTextW(macroName, L"");
        refreshMacroSelector(); updateMacroList();
        SetWindowTextW(errorLabel, L"");
    } catch (const std::exception& e) { SetWindowTextW(errorLabel, utf8ToWide(e.what()).c_str()); }
}

bool App::macroShouldContinue(bool respectToggle) const {
    return alive && !macroStop && (!respectToggle || (active && currentMode == MODE_MACRO));
}

void App::runMacroAsync(std::vector<Json> runBlocks, bool respectToggle) {
    bool expected = false;
    if (runBlocks.empty() || !macroRunning.compare_exchange_strong(expected, true)) return;
    macroStop = false;
    std::thread([this, blocksToRun = std::move(runBlocks), respectToggle]() {
        this->runBlocks(blocksToRun, respectToggle);
        macroRunning = false;
    }).detach();
}

void App::runBlocks(const std::vector<Json>& runBlocks, bool respectToggle) {
    for (const Json& block : runBlocks) {
        if (!macroShouldContinue(respectToggle)) break;
        executeBlock(block, respectToggle);
    }
}

void App::executeBlock(const Json& block, bool respectToggle) {
    const Json* command = block.get(L"command");
    const Json* value = block.get(L"value");
    if (!command) return;
    const std::wstring cmd = command->asString();
    try {
        if (cmd == L"keyboard" && value) sendKeyboardKey(value->asString());
        else if (cmd == L"mouse" && value) sendMouseClick(value->asString() == L"left" ? 0 : 1);
        else if (cmd == L"mousemove" && value) {
            const Json* x = value->get(L"x"); const Json* y = value->get(L"y");
            if (x && y) SetCursorPos(x->asInt(), y->asInt());
        } else if (cmd == L"delay" && value) {
            Sleep(static_cast<DWORD>(std::max(0, value->asInt())));
        } else if (cmd == L"for" && value) {
            const Json* count = value->get(L"count");
            const Json* nested = value->get(L"blocks");
            if (nested && nested->isArray()) {
                const int repetitions = std::clamp(count ? count->asInt(1) : 1, 0, 100000);
                for (int i = 0; i < repetitions && macroShouldContinue(respectToggle); ++i)
                    runBlocks(nested->array, respectToggle);
            }
        } else if (cmd == L"while" && value) {
            const Json* nested = value->get(L"blocks");
            const Json* condition = value->get(L"condition");
            const Json* key = value->get(L"key");
            const bool keyHeld = condition && condition->asString() == L"key_held";
            if (nested && nested->isArray()) {
                while (macroShouldContinue(respectToggle)) {
                    if (keyHeld) {
                        const int vk = key ? parseKey(key->asString()) : 0;
                        if (!vk || !(GetAsyncKeyState(vk) & 0x8000)) break;
                    }
                    runBlocks(nested->array, respectToggle);
                    if (nested->array.empty()) Sleep(1);
                }
            }
        }
    } catch (...) {
        // Ignore invalid macro values, as the Python runner does.
    }
}

void App::handleMouse(int button, bool pressed) {
    if (!active || currentMode == MODE_AUTO || currentMode == MODE_MACRO) return;
    if (currentMode == MODE_BURST && pressed) {
        bool expected = false;
        if (!burstRunning[button].compare_exchange_strong(expected, true)) return;
        std::thread([this, button]() {
            const int count = repetitions;
            for (int i = 0; i < count && alive && active && currentMode == MODE_BURST; ++i) {
                Sleep(static_cast<DWORD>(std::max(0, delayMs.load())));
                sendMouseClick(button);
            }
            burstRunning[button] = false;
        }).detach();
    } else if (currentMode == MODE_HOLD) {
        if (pressed) {
            bool expected = false;
            if (!holding[button].compare_exchange_strong(expected, true)) return;
            std::thread([this, button]() {
                while (alive && active && currentMode == MODE_HOLD && holding[button]) {
                    sendMouseClick(button);
                    Sleep(static_cast<DWORD>(std::max(0, delayMs.load())));
                }
            }).detach();
        } else holding[button] = false;
    }
}

LRESULT CALLBACK mouseHookProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && g_app) {
        const auto* event = reinterpret_cast<MSLLHOOKSTRUCT*>(lParam);
        if (!(event->flags & LLMHF_INJECTED)) {
            if (wParam == WM_LBUTTONDOWN) g_app->handleMouse(0, true);
            else if (wParam == WM_LBUTTONUP) g_app->handleMouse(0, false);
            else if (wParam == WM_RBUTTONDOWN) g_app->handleMouse(1, true);
            else if (wParam == WM_RBUTTONUP) g_app->handleMouse(1, false);
        }
    }
    return CallNextHookEx(g_mouseHook, code, wParam, lParam);
}

LRESULT CALLBACK keyboardHookProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION && g_app && g_app->capturingHotkey &&
        (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN)) {
        const auto* key = reinterpret_cast<KBDLLHOOKSTRUCT*>(lParam);
        const UINT vk = key->vkCode;
        if (vk != VK_SHIFT && vk != VK_CONTROL && vk != VK_MENU && vk != VK_LWIN && vk != VK_RWIN) {
            UINT modifiers = 0;
            if (GetAsyncKeyState(VK_CONTROL) & 0x8000) modifiers |= MOD_CONTROL;
            if (GetAsyncKeyState(VK_MENU) & 0x8000) modifiers |= MOD_ALT;
            if (GetAsyncKeyState(VK_SHIFT) & 0x8000) modifiers |= MOD_SHIFT;
            if ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) modifiers |= MOD_WIN;
            PostMessageW(g_app->window, WM_CAPTURE_KEY, vk, modifiers);
        }
    }
    return CallNextHookEx(g_keyboardHook, code, wParam, lParam);
}

LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    App* app = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        app = static_cast<App*>(create->lpCreateParams);
        app->window = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    }
    if (!app) return DefWindowProcW(hwnd, message, wParam, lParam);
    switch (message) {
    case WM_CREATE:
        app->buildUi();
        SetTimer(hwnd, 1, 100, nullptr);
        return 0;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case ID_MODE:
            if (HIWORD(wParam) == CBN_SELCHANGE) app->setMode(static_cast<int>(SendMessageW(app->mode, CB_GETCURSEL, 0, 0)));
            break;
        case ID_TOGGLE: app->toggleActive(); break;
        case ID_APPLY: app->applySettings(); break;
        case ID_AUTO_BUTTON:
            if (HIWORD(wParam) == CBN_SELCHANGE)
                app->autoButton = static_cast<int>(SendMessageW(app->buttonCombo, CB_GETCURSEL, 0, 0));
            break;
        case ID_DELAY:
        case ID_REPETITIONS:
            if (HIWORD(wParam) == EN_KILLFOCUS) app->applySettings();
            break;
        case ID_REBIND: app->startCapture(); break;
        case ID_MACRO_SELECTOR:
            if (HIWORD(wParam) == CBN_SELCHANGE) app->selectMacro();
            break;
        case ID_ADD_BLOCK: app->addOrEditBlock(false, false); break;
        case ID_ADD_CHILD: app->addOrEditBlock(false, true); break;
        case ID_EDIT_BLOCK: app->addOrEditBlock(true, false); break;
        case ID_REMOVE_BLOCK: app->removeBlock(); break;
        case ID_MOVE_UP: app->moveBlock(-1); break;
        case ID_MOVE_DOWN: app->moveBlock(1); break;
        case ID_NEW_MACRO:
            app->blocks.clear(); SetWindowTextW(app->macroName, L"");
            app->refreshMacroSelector(); app->updateMacroList(); SetWindowTextW(app->errorLabel, L"");
            break;
        case ID_SAVE_MACRO: app->saveCurrentMacro(); break;
        case ID_DELETE_MACRO: app->deleteCurrentMacro(); break;
        case ID_TEST_MACRO: {
            std::lock_guard<std::mutex> guard(app->macroMutex);
            app->runMacroAsync(app->blocks, false);
            break;
        }
        case ID_STOP_MACRO: app->macroStop = true; break;
        case ID_MACROS:
            if (HIWORD(wParam) == LBN_DBLCLK) app->addOrEditBlock(true, false);
            break;
        }
        return 0;
    case WM_HOTKEY:
        if (wParam == 1) app->toggleActive();
        else if (wParam == 2) app->setMode((app->currentMode + 1) % 4);
        return 0;
    case WM_CAPTURE_KEY:
        app->setCapturedHotkey(static_cast<UINT>(wParam), static_cast<UINT>(lParam));
        return 0;
    case WM_TIMER:
        app->refresh();
        return 0;
    case WM_CLOSE:
        app->alive = false;
        app->active = false;
        app->macroStop = true;
        app->holding[0] = false; app->holding[1] = false;
        if (g_mouseHook) { UnhookWindowsHookEx(g_mouseHook); g_mouseHook = nullptr; }
        if (g_keyboardHook) { UnhookWindowsHookEx(g_keyboardHook); g_keyboardHook = nullptr; }
        UnregisterHotKey(hwnd, 1); UnregisterHotKey(hwnd, 2);
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void workerLoop(App* app) {
    while (app->alive) {
        if (app->active && app->currentMode == MODE_AUTO) {
            sendMouseClick(app->autoButton);
            Sleep(static_cast<DWORD>(std::max(1, app->delayMs.load())));
        } else Sleep(30);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCommand) {
    INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    WNDCLASSW windowClass = {};
    windowClass.lpfnWndProc = windowProc;
    windowClass.hInstance = instance;
    windowClass.lpszClassName = L"SmartAutoClickerWindow";
    windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    windowClass.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    if (!RegisterClassW(&windowClass)) return 1;

    App app;
    g_app = &app;
    HWND window = CreateWindowExW(0, windowClass.lpszClassName, L"Auto Clicker",
        WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
        CW_USEDEFAULT, CW_USEDEFAULT, 620, 710, nullptr, nullptr, instance, &app);
    if (!window) return 1;
    ShowWindow(window, showCommand);
    g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouseHookProc, instance, 0);
    g_keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, keyboardHookProc, instance, 0);
    std::thread worker(workerLoop, &app);
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    app.alive = false;
    if (worker.joinable()) worker.join();
    return static_cast<int>(message.wParam);
}
