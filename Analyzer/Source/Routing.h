#pragma once
#include <algorithm>

namespace analyzer {
// JUCE backends may pack enabled channels or leave null pointers at inactive
// positions. A single verified physical route must expose exactly one of each.
template<class Sample>
inline Sample* onlyActiveChannel(Sample* const* channels, int count) noexcept {
    if (!channels || count <= 0) return nullptr;
    Sample* result = nullptr;
    for (int i = 0; i < count; ++i) {
        if (!channels[i]) continue;
        if (result) return nullptr;
        result = channels[i];
    }
    return result;
}

inline void silenceOutputs(float* const* channels, int count, int samples) noexcept {
    if (!channels || samples <= 0) return;
    for (int i = 0; i < count; ++i)
        if (channels[i]) std::fill_n(channels[i], samples, 0.f);
}

inline bool authorizedRoute(bool confirmed, unsigned approvedGeneration,
                            unsigned currentGeneration, int rate) noexcept {
    return confirmed && approvedGeneration == currentGeneration && rate > 0;
}
}
