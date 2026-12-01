#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct ShuangpinProfile
{
    std::string name;
    std::unordered_map<std::string, std::string> initials;
    std::unordered_map<std::string, std::string> zero_initials;
    std::unordered_map<std::string, std::string> finals;
};

// Compatibility metadata for persisted composition types. No double-pinyin layouts exist.
const ShuangpinProfile &GetXiaoheShuangpinProfile();
const ShuangpinProfile &GetShuangpinProfile(std::string_view name);
bool ShuangpinProfileUsesSemicolonFinal(const ShuangpinProfile &profile);
