#include "shuangpin_profile.h"
const ShuangpinProfile &GetXiaoheShuangpinProfile()
{
    static const ShuangpinProfile retired;
    return retired;
}
const ShuangpinProfile &GetShuangpinProfile(std::string_view)
{
    return GetXiaoheShuangpinProfile();
}
bool ShuangpinProfileUsesSemicolonFinal(const ShuangpinProfile &)
{
    return false;
}
