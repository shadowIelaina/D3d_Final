#pragma once
// 极简 INI 解析（零第三方依赖）：[section] + key=value，'#' / ';' 注释，UTF-8（跳过 BOM）。
// 只服务世界数据层（assets/islands/island_XX.ini，后续 progress.ini）：
//   · 节名/键名大小写不敏感（内部统一小写比较），值保留原样去首尾空白
//   · 重复键以最后一次为准（后写覆盖前写），解析期打 WARN 不崩
//   · 未知键不报错：调用方用 Keys() 自己比对已知清单后打 WARN
#include <cstdint>
#include <string>
#include <vector>

namespace si {

struct IniEntry {
    std::string section;   // 已小写；顶层（无节）为空串
    std::string key;       // 已小写
    std::string value;     // 原样（已去首尾空白与注释）
    int line = 0;          // 1 起的物理行号，便于 WARN 定位
};

class IniDoc {
public:
    // 读文件；失败（不存在/打不开/内嵌 NUL）返回 false 并打 ERROR
    bool Load(const std::wstring& path);

    bool Has(const char* section, const char* key) const;
    std::string GetString(const char* section, const char* key, const char* fallback = "") const;
    bool GetUInt(const char* section, const char* key, uint32_t& out) const;
    bool GetFloat(const char* section, const char* key, float& out) const;
    // 逗号分隔的两个浮点，如 "center = 0, -14.5"
    bool GetFloat2(const char* section, const char* key, float& x, float& z) const;

    std::vector<std::string> Keys(const char* section) const;      // 去重、保出现顺序
    std::vector<std::string> Sections() const;                     // 去重、保出现顺序（不含顶层）
    int LineOf(const char* section, const char* key) const;        // 0 = 不存在

    size_t Size() const { return m_entries.size(); }
    const std::vector<IniEntry>& Entries() const { return m_entries; }

private:
    const IniEntry* Find(const char* section, const char* key) const;

    std::vector<IniEntry> m_entries;
};

}  // namespace si
