#include "HyRemote/hycontrolabi_v1.h"

#include <cstddef>
#include <type_traits>

static_assert(sizeof(HyHeader) == 16 && alignof(HyHeader) == 4);
static_assert(sizeof(HyCapsV1) == 32 && sizeof(HyPrepareV1) == 48);
static_assert(sizeof(HyEventV1) == 48 && sizeof(HyStopInfoV1) == 32);
static_assert(sizeof(HyHostV1) == 32 && sizeof(HyProviderV1) == 80);
static_assert(offsetof(HyProviderV1, destroy) == 72);
static_assert(std::is_standard_layout_v<HyHeader> && std::is_standard_layout_v<HyProviderV1>);
static_assert(std::is_same_v<decltype(HyHostV1::post_event), HyResult(HY_CALL *)(HyInstance, const HyEventV1 *)>);
static_assert(std::is_same_v<decltype(HyProviderV1::query_table), HyResult(HY_CALL *)(HyRun, uint32_t, uint16_t, uint16_t, const HyHeader **)>);
static_assert(std::is_same_v<HyQuery, HyResult(HY_CALL *)(uint16_t, uint16_t, const HyProviderV1 **)>);
