#include "../Source/Measurement.h"
#include "../../Source/RockmanCore.h"
#include <iostream>
using namespace analyzer;
int main(){
    for(int fs:{44100,48000,96000}){
        auto p=makePlan(fs,-40,Mode::sine);
        if(p.segments.size()!=1) return 1;
        auto y=p.stimulus; for(auto& a:y) if(std::abs(a)>.010001) return 2;
        const auto s=p.segments.front(); for(size_t i=s.begin;i<s.end;++i) y[i]=float(.5*std::sin(2*pi*1000*i/fs)+.05*std::sin(2*pi*2000*i/fs));
        auto h=harmonics(y,s.begin,s.end,1000,fs);
        if(std::abs(h.thdPercent-10)>.05) return 3;
        auto f=spectrum(y,s.begin,8192); auto k=std::max_element(f.begin(),f.end())-f.begin();
        if(std::abs(double(k)*fs/8192-1000)>fs/8192.0) return 4;
        auto rows=response(p,p.stimulus);if(rows.size()!=1||std::abs(rows[0].gainDb)>.0001)return 5;
        std::vector<Response> baseline{{100,0,0,0},{10000,20,0,0}};
        auto corrected=response(p,p.stimulus,{},0,baseline);
        if(std::abs(corrected[0].referenceDb-10)>.0001)return 10;
        auto loop=p.stimulus;std::fill(loop.begin(),loop.end(),0);loop[p.marker+123]=.01f;
        if(loopbackDelay(p,loop)!=123)return 6;
        rockman::Core c;c.prepare(fs);for(float a:y)if(!std::isfinite(c.process(a)))return 7;
    }
    auto p=makePlan(48000,0,Mode::calibration);if(p.levelDb!=-18||p.segments.size()!=31)return 8;
    auto file=std::filesystem::temp_directory_path()/"rockman_analyzer_test.wav"; writeFloatWav(file,{.5f,-.5f},48000);
    std::ifstream in(file,std::ios::binary);std::vector<char> b((std::istreambuf_iterator<char>(in)),{});in.close();std::filesystem::remove(file);
    if(b.size()!=64||b[20]!=3||b[34]!=32||b[52]!=8||b[59]!=63||uint8_t(b[63])!=191)return 9;
    std::cout<<"PASS: level cap, sine response, FFT, THD, loopback marker, core, IEEE float WAV\n";
}
