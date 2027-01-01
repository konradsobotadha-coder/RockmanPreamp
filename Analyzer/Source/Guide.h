#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace analyzer {
inline constexpr int guideSteps=25;
inline constexpr std::array<const char*,5> controlNames{"GAIN 1","GAIN 2","BASS","TREBLE","VOLUME"};
inline constexpr std::array<const char*,5> controlKeys{"gain1","gain2","bass","treble","volume"};

inline constexpr std::array<double,2> gainTargets(int step) noexcept {
    const auto index=std::clamp(step,0,guideSteps-1);
    return {double(index/5)/4.0,double(index%5)/4.0};
}

// EQ model controls use -1..+1, whereas physical travel is 0..1.
inline constexpr std::array<double,5> travelTargets(double g1,double g2,double bass,double treble,double master) noexcept {
    auto clamp=[](double v){return std::clamp(v,0.0,1.0);};
    return {clamp(g1),clamp(g2),clamp((bass+1.0)/2.0),clamp((treble+1.0)/2.0),clamp(master)};
}

// Schematic 270-degree dial, not a measured JHS mechanical travel specification.
// Approximate clock positions rounded to five minutes, 7:30 -> 12:00 -> 4:30.
inline int approximateClockMinutes(double travel) noexcept {
    auto ticks=std::lround((450.0+540.0*std::clamp(travel,0.0,1.0))/5.0);
    return int(ticks*5)%720;
}

enum class GuideStage { route, calibrate, calibrating, setPedal, arm, measure, capture, exportCapture, next, finished };
inline constexpr GuideStage guideStage(bool routeReady,bool calibrated,bool busy,bool calibrationRun,
                                        bool matchingComplete,bool exported,bool positionsConfirmed,
                                        bool armed,int step) noexcept {
    if(busy)return calibrationRun?GuideStage::calibrating:GuideStage::capture;
    if(!routeReady)return GuideStage::route;
    if(!calibrated)return GuideStage::calibrate;
    if(exported)return step>=guideSteps-1?GuideStage::finished:GuideStage::next;
    if(matchingComplete)return GuideStage::exportCapture;
    if(!positionsConfirmed)return GuideStage::setPedal;
    return armed?GuideStage::measure:GuideStage::arm;
}
}
