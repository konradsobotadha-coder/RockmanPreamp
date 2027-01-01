#pragma once
#include <cmath>
#include <algorithm>
namespace rockman {
struct Params { float gain1=.25f,gain2=.25f,bass=0,treble=0,master=.5f; };
inline float db(float x) noexcept { return std::pow(10.f,x/20.f); }
struct Smooth {
 float value=0, target=0, a=0;
 void prepare(double fs,float v) { value=target=v; a=std::exp(-1.0/(.02*fs)); }
 float next() noexcept { return value=target+a*(value-target); }
};
struct LP {
 float z=0,a=0;
 void prepare(double fs,float hz) { z=0; a=std::exp(-6.283185307179586*hz/fs); }
 float process(float x) noexcept { return z=(1-a)*x+a*z; }
};
inline float clip(float x,float positive,float negative) noexcept { const float r=x>=0?positive:negative; return r*std::tanh(x/r); }
struct Core {
 LP inputDC, low, high, stage1LP, stage2LP, outputDC;
 Smooth g1,g2,b,t,m;
 void prepare(double fs,Params p={}) {
  inputDC.prepare(fs,18); low.prepare(fs,180); high.prepare(fs,3200); stage1LP.prepare(fs,14000); stage2LP.prepare(fs,18000); outputDC.prepare(fs,12);
  g1.prepare(fs,db(30*p.gain1)); g2.prepare(fs,db(24*p.gain2)); b.prepare(fs,db(12*p.bass)-1); t.prepare(fs,db(12*p.treble)-1); m.prepare(fs,p.master*p.master);
 }
 void set(Params p) noexcept { g1.target=db(30*p.gain1); g2.target=db(24*p.gain2); b.target=db(12*p.bass)-1; t.target=db(12*p.treble)-1; m.target=p.master*p.master; }
 float process(float x) noexcept {
  x-=inputDC.process(x);
  x=stage1LP.process(clip(x*g1.next(),.85f,.72f));
  const float l=low.process(x), h=x-high.process(x);
  x+=b.next()*l+t.next()*h;
  x=stage2LP.process(clip(x*g2.next(),1.1f,.95f));
  x-=outputDC.process(x);
  return x*m.next();
 }
};
}
