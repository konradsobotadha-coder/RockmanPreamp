#pragma once
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <vector>

namespace analyzer {
constexpr double pi = std::numbers::pi_v<double>;
inline double db(double a) { return 20.0 * std::log10(std::max(std::abs(a), 1e-12)); }
enum class Mode { sweep, sine, multitone, impulse, calibration };
struct Segment { double hz; size_t begin, end; };
struct Plan {
    int rate = 48000;
    double levelDb = -40;
    Mode mode = Mode::sweep;
    std::vector<float> stimulus;
    std::vector<Segment> segments;
    size_t marker = 0;
};
inline Plan makePlan(int fs, double level, Mode mode, double tone = 1000) {
    if (fs < 8000 || fs > 384000 || !std::isfinite(level) || !std::isfinite(tone))
        throw std::invalid_argument("Invalid sample rate or level");
    Plan p; p.rate=fs; p.levelDb=std::clamp(level,-80.0,-18.0); p.mode=mode;
    auto sec=[fs](double s){return static_cast<size_t>(std::llround(s*fs));};
    const double amplitude=std::pow(10.0,p.levelDb/20);
    p.stimulus.resize(sec(.3),0);
    // Quiet marker for loopback delay estimation only; not used to infer DUT latency.
    p.marker=p.stimulus.size(); p.stimulus.resize(p.marker+sec(.3),0);
    p.stimulus[p.marker]=static_cast<float>(std::min(amplitude,0.01));
    auto append=[&](double hz, double duration, Mode kind){
        const auto start=p.stimulus.size(), n=sec(duration), fade=sec(.025);
        p.stimulus.resize(start+n);
        for(size_t i=0;i<n;++i){
            const auto t=double(i)/fs;
            double v=std::sin(2*pi*hz*t);
            if(kind==Mode::multitone) v=(std::sin(2*pi*137*t)+std::sin(2*pi*997*t)+std::sin(2*pi*3101*t))/3;
            if(kind==Mode::impulse) v=i==n/2?1:0;
            const double env=std::min({1.0,double(i)/fade,double(n-1-i)/fade});
            p.stimulus[start+i]=static_cast<float>(amplitude*v*env);
        }
        // Analyze last 0.4 seconds of steady state, before fade-out.
        p.segments.push_back({hz,start+sec(duration-.50),start+sec(duration-.10)});
    };
    if(mode==Mode::sweep || mode==Mode::calibration){
        for(int i=0;i<=30;++i){
            const double f=20.0*std::pow(1000.0,i/30.0);
            if(f<=fs*.42) append(f,1.0,Mode::sine);
        }
    } else append(std::clamp(tone,20.0,fs*.42),2.0,mode);
    p.stimulus.resize(p.stimulus.size()+sec(.3),0);
    return p;
}
inline double toneAmplitude(const std::vector<float>& x, size_t begin, size_t end, double hz, double fs) {
    if(begin>=end || end-begin<2 || end>x.size() || hz<=0 || hz>=fs/2) return 0;
    double re=0,im=0,sum=0;
    const auto n=end-begin;
    for(size_t i=0;i<n;++i){
        double w=.5-.5*std::cos(2*pi*i/double(n-1)), phase=2*pi*hz*i/fs;
        re+=x[begin+i]*w*std::cos(phase); im-=x[begin+i]*w*std::sin(phase); sum+=w;
    }
    return sum>0?2*std::hypot(re,im)/sum:0;
}
inline size_t loopbackDelay(const Plan& p,const std::vector<float>& y) {
    if(y.size()<=p.marker) throw std::runtime_error("Incomplete calibration");
    auto end=std::min(y.size(),p.marker+size_t(p.rate*.2));
    auto it=std::max_element(y.begin()+p.marker,y.begin()+end,[](float a,float b){return std::abs(a)<std::abs(b);});
    if(std::abs(*it)<1e-5f) throw std::runtime_error("No loopback marker detected");
    return size_t(it-y.begin())-p.marker;
}
struct Response { double hz, gainDb, referenceDb, modelDb; };
inline std::vector<Response> response(const Plan& p,const std::vector<float>& y,
    const std::vector<float>& model={},size_t delay=0,const std::vector<Response>& baseline={}) {
    std::vector<Response> rows;
    if(p.mode!=Mode::sweep && p.mode!=Mode::calibration && p.mode!=Mode::sine) return rows;
    for(const auto& s:p.segments){
        auto a=toneAmplitude(p.stimulus,s.begin,s.end,s.hz,p.rate);
        if(s.end+delay>y.size()) break;
        double g=db(toneAmplitude(y,s.begin+delay,s.end+delay,s.hz,p.rate)/std::max(a,1e-12));
        double ref=std::numeric_limits<double>::quiet_NaN();
        auto it=std::lower_bound(baseline.begin(),baseline.end(),s.hz,[](const Response& row,double f){return row.hz<f;});
        if(it!=baseline.end()&&std::abs(it->hz-s.hz)<.001)ref=it->gainDb;
        else if(it!=baseline.begin()&&it!=baseline.end()){
            const auto& a=*(it-1);const auto& b=*it;
            double t=std::log(s.hz/a.hz)/std::log(b.hz/a.hz);
            ref=a.gainDb+t*(b.gainDb-a.gainDb);
        }
        double md=std::numeric_limits<double>::quiet_NaN();
        if(model.size()>=s.end) md=db(toneAmplitude(model,s.begin,s.end,s.hz,p.rate)/std::max(a,1e-12));
        rows.push_back({s.hz,g,ref,md});
    }
    return rows;
}
struct Harmonics { std::vector<double> amplitudes; double thdPercent=0; };
inline Harmonics harmonics(const std::vector<float>& y,size_t begin,size_t end,double hz,double fs){
    Harmonics h;
    for(int k=1;k<=10 && k*hz<fs/2;++k) h.amplitudes.push_back(toneAmplitude(y,begin,end,hz*k,fs));
    if(h.amplitudes.empty() || h.amplitudes[0]<1e-8){h.thdPercent=std::numeric_limits<double>::quiet_NaN();return h;}
    double power=0; for(size_t k=1;k<h.amplitudes.size();++k) power+=h.amplitudes[k]*h.amplitudes[k];
    h.thdPercent=100*std::sqrt(power)/h.amplitudes[0]; return h;
}
inline std::vector<double> spectrum(const std::vector<float>& x,size_t start,size_t n=8192){
    if(n<2 || (n&(n-1)) || start>x.size() || n>x.size()-start) return {};
    std::vector<std::complex<double>> a(n);
    double sum=0;
    for(size_t i=0;i<n;++i){double w=.5-.5*std::cos(2*pi*i/(n-1));a[i]=x[start+i]*w;sum+=w;}
    for(size_t i=1,j=0;i<n;++i){size_t bit=n>>1;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j)std::swap(a[i],a[j]);}
    for(size_t len=2;len<=n;len<<=1){
        std::complex<double> root=std::polar(1.0,-2*pi/len);
        for(size_t i=0;i<n;i+=len){std::complex<double> w=1;for(size_t j=0;j<len/2;++j){auto u=a[i+j],v=a[i+j+len/2]*w;a[i+j]=u+v;a[i+j+len/2]=u-v;w*=root;}}
    }
    std::vector<double> out(n/2+1);for(size_t i=0;i<out.size();++i)out[i]=db(std::abs(a[i])*(i==0||i==n/2?1:2)/sum);return out;
}
inline void writeFloatWav(const std::filesystem::path& path,const std::vector<float>& x,int fs){
    if(x.size()>(UINT32_MAX-48)/4) throw std::runtime_error("WAV too large");
    std::ofstream out(path,std::ios::binary); if(!out)throw std::runtime_error("Cannot open WAV");
    auto u16=[&](uint16_t v){for(int i=0;i<2;++i)out.put(char(v>>(8*i)));};
    auto u32=[&](uint32_t v){for(int i=0;i<4;++i)out.put(char(v>>(8*i)));};
    const auto bytes=uint32_t(x.size()*4);
    out.write("RIFF",4);u32(bytes+48);out.write("WAVEfmt ",8);u32(16);u16(3);u16(1);u32(fs);u32(fs*4);u16(4);u16(32);
    out.write("fact",4);u32(4);u32(uint32_t(x.size()));
    out.write("data",4);u32(bytes);
    for(float a:x) { uint32_t bits=0; static_assert(sizeof(bits)==sizeof(a)); std::memcpy(&bits,&a,4);u32(bits); }
    if(!out)throw std::runtime_error("WAV write failed");
}
}
