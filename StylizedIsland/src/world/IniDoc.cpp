#include "world/IniDoc.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "core/Log.h"

namespace si {
namespace {

std::string Trim(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r')) ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r')) --e;
    return s.substr(b, e - b);
}

std::string ToLower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

// 仅用于日志输出：非 ASCII 字符按 '?' 显示（不影响实际文件读写）
std::string WideToNarrowForLog(const std::wstring& w) {
    std::string out;
    out.reserve(w.size());
    for (wchar_t c : w) out.push_back((c > 0 && c < 128) ? static_cast<char>(c) : '?');
    return out;
}

// 去掉行内注释（'#' / ';' 之后全部丢弃）后去首尾空白
std::string StripComment(const std::string& s) {
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '#' || s[i] == ';') return Trim(s.substr(0, i));
    }
    return Trim(s);
}

// 严格解析：整段必须被消费（'12abc' 视为失败），并排除 nan/inf
bool ParseFloatStrict(const std::string& text, float& out) {
    const std::string t = Trim(text);
    if (t.empty()) return false;
    char* end = nullptr;
    const float v = std::strtof(t.c_str(), &end);
    if (end == t.c_str()) return false;
    while (end && (*end == ' ' || *end == '\t')) ++end;
    if (end && *end != '\0') return false;
    if (!(v == v) || v > 3.0e38f || v < -3.0e38f) return false;   // NaN / Inf
    out = v;
    return true;
}

bool ParseUIntStrict(const std::string& text, uint32_t& out) {
    const std::string t = Trim(text);
    if (t.empty()) return false;
    char* end = nullptr;
    const unsigned long v = std::strtoul(t.c_str(), &end, 10);
    if (end == t.c_str()) return false;
    while (end && (*end == ' ' || *end == '\t')) ++end;
    if (end && *end != '\0') return false;
    if (v > 0xFFFFFFFFul) return false;
    out = static_cast<uint32_t>(v);
    return true;
}

}  // namespace

bool IniDoc::Load(const std::wstring& path) {
    m_entries.clear();

    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) {
        LogError("INI 打开失败: %s", WideToNarrowForLog(path).c_str());
        return false;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    std::string text = buffer.str();

    // UTF-8 BOM
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }
    if (text.find('\0') != std::string::npos) {
        LogError("INI 含内嵌 NUL，按文本文件使用失败: %s", WideToNarrowForLog(path).c_str());
        return false;
    }

    std::string section;
    int line = 0;
    size_t pos = 0;
    while (pos <= text.size()) {
        const size_t nl = text.find('\n', pos);
        const bool last = (nl == std::string::npos);
        std::string raw = text.substr(pos, last ? std::string::npos : nl - pos);
        pos = last ? text.size() + 1 : nl + 1;
        ++line;

        const std::string t = Trim(raw);
        if (t.empty()) continue;
        if (t[0] == '#' || t[0] == ';') continue;

        if (t[0] == '[') {
            const size_t close = t.find(']');
            if (close == std::string::npos) {
                LogWarn("INI 第 %d 行：节头缺少 ']'，已忽略: %s", line, t.c_str());
                continue;
            }
            section = ToLower(Trim(t.substr(1, close - 1)));
            if (section.empty()) LogWarn("INI 第 %d 行：节名为空", line);
            continue;
        }

        const size_t eq = t.find('=');
        if (eq == std::string::npos) {
            LogWarn("INI 第 %d 行：缺少 '='，已忽略: %s", line, t.c_str());
            continue;
        }
        const std::string key = ToLower(Trim(t.substr(0, eq)));
        const std::string value = StripComment(t.substr(eq + 1));
        if (key.empty()) {
            LogWarn("INI 第 %d 行：键名为空，已忽略", line);
            continue;
        }

        bool replaced = false;
        for (IniEntry& e : m_entries) {
            if (e.section == section && e.key == key) {
                LogWarn("INI 第 %d 行：重复键 [%s] %s（原在第 %d 行），以本行为准", line, section.c_str(),
                        key.c_str(), e.line);
                e.value = value;
                e.line = line;
                replaced = true;
                break;
            }
        }
        if (!replaced) m_entries.push_back({section, key, value, line});
    }

    LogInfo("INI 已载入: %s（%zu 条键值）", WideToNarrowForLog(path).c_str(), m_entries.size());
    return true;
}

const IniEntry* IniDoc::Find(const char* section, const char* key) const {
    const std::string s = ToLower(section ? section : "");
    const std::string k = ToLower(key ? key : "");
    for (const IniEntry& e : m_entries) {
        if (e.section == s && e.key == k) return &e;
    }
    return nullptr;
}

bool IniDoc::Has(const char* section, const char* key) const { return Find(section, key) != nullptr; }

std::string IniDoc::GetString(const char* section, const char* key, const char* fallback) const {
    const IniEntry* e = Find(section, key);
    if (!e) return fallback ? std::string(fallback) : std::string();
    return e->value;
}

bool IniDoc::GetUInt(const char* section, const char* key, uint32_t& out) const {
    const IniEntry* e = Find(section, key);
    if (!e) return false;
    if (!ParseUIntStrict(e->value, out)) {
        LogWarn("INI 第 %d 行：[%s] %s = '%s' 不是合法无符号整数", e->line, e->section.c_str(), e->key.c_str(),
                e->value.c_str());
        return false;
    }
    return true;
}

bool IniDoc::GetFloat(const char* section, const char* key, float& out) const {
    const IniEntry* e = Find(section, key);
    if (!e) return false;
    if (!ParseFloatStrict(e->value, out)) {
        LogWarn("INI 第 %d 行：[%s] %s = '%s' 不是合法浮点数", e->line, e->section.c_str(), e->key.c_str(),
                e->value.c_str());
        return false;
    }
    return true;
}

bool IniDoc::GetFloat2(const char* section, const char* key, float& x, float& z) const {
    const IniEntry* e = Find(section, key);
    if (!e) return false;
    const size_t comma = e->value.find(',');
    if (comma == std::string::npos) {
        LogWarn("INI 第 %d 行：[%s] %s = '%s' 应为 'x, z' 两个数", e->line, e->section.c_str(),
                e->key.c_str(), e->value.c_str());
        return false;
    }
    float fx = 0.0f, fz = 0.0f;
    if (!ParseFloatStrict(e->value.substr(0, comma), fx) || !ParseFloatStrict(e->value.substr(comma + 1), fz)) {
        LogWarn("INI 第 %d 行：[%s] %s = '%s' 应为 'x, z' 两个数", e->line, e->section.c_str(),
                e->key.c_str(), e->value.c_str());
        return false;
    }
    x = fx;
    z = fz;
    return true;
}

std::vector<std::string> IniDoc::Keys(const char* section) const {
    const std::string s = ToLower(section ? section : "");
    std::vector<std::string> out;
    for (const IniEntry& e : m_entries) {
        if (e.section != s) continue;
        bool seen = false;
        for (const std::string& k : out) {
            if (k == e.key) {
                seen = true;
                break;
            }
        }
        if (!seen) out.push_back(e.key);
    }
    return out;
}

std::vector<std::string> IniDoc::Sections() const {
    std::vector<std::string> out;
    for (const IniEntry& e : m_entries) {
        bool seen = false;
        for (const std::string& s : out) {
            if (s == e.section) {
                seen = true;
                break;
            }
        }
        if (!seen) out.push_back(e.section);
    }
    return out;
}

int IniDoc::LineOf(const char* section, const char* key) const {
    const IniEntry* e = Find(section, key);
    return e ? e->line : 0;
}

}  // namespace si
