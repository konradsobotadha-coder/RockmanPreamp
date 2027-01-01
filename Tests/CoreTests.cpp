#include "../Source/RockmanCore.h"
#include <iostream>
int main(){
 for(double fs:{44100.,48000.,96000.,192000.}){
  rockman::Core c; c.prepare(fs*4); for(int n=0;n<1000;++n)if(c.process(0)!=0)return 1;
  for(float g:{0.f,.5f,1.f}){c.set({g,g,1,-1,1});for(int n=0;n<20000;++n){float y=c.process(.8f*std::sin(6.2831853*1000*n/(fs*4)));if(!std::isfinite(y)||std::abs(y)>3)return 2;}}
  c.set({1,1,0,0,0});float y=0;for(int n=0;n<static_cast<int>(fs*4);++n)y=c.process(.5f*std::sin(6.2831853*1000*n/(fs*4)));if(std::abs(y)>1e-5)return 3;
 }
 std::cout<<"Core smoke tests passed\n";
}
