#include "../Source/Guide.h"
#include <iostream>
using namespace analyzer;
int main() {
    bool visited[5][5]{};
    for(int step=0;step<guideSteps;++step){
        auto v=gainTargets(step);
        const int i=int(v[0]*4),j=int(v[1]*4);
        if(i!=step/5||j!=step%5||visited[i][j])return 1;
        visited[i][j]=true;
    }
    for(auto& row:visited)for(bool v:row)if(!v)return 2;
    auto values=travelTargets(.25,.75,-1.,0.,.5);
    if(values!=std::array<double,5>{.25,.75,0.,.5,.5})return 3;
    if(travelTargets(-1,2,-2,2,2)!=std::array<double,5>{0.,1.,0.,1.,1.})return 4;
    if(approximateClockMinutes(0)!=450||approximateClockMinutes(.25)!=585||
       approximateClockMinutes(.5)!=0||approximateClockMinutes(.75)!=135||
       approximateClockMinutes(1)!=270)return 5;
    auto stage=[](bool r,bool c,bool busy,bool cal,bool done,bool exported,bool pos,bool arm,int step) {
        return guideStage(r,c,busy,cal,done,exported,pos,arm,step);
    };
    if(stage(false,false,false,false,false,false,false,false,0)!=GuideStage::route||
       stage(true,false,false,false,false,false,false,false,0)!=GuideStage::calibrate||
       stage(true,false,true,true,false,false,false,false,0)!=GuideStage::calibrating||
       stage(true,true,false,false,false,false,false,false,0)!=GuideStage::setPedal||
       stage(true,true,false,false,false,false,true,false,0)!=GuideStage::arm||
       stage(true,true,false,false,false,false,true,true,0)!=GuideStage::measure||
       stage(true,true,true,false,false,false,false,false,0)!=GuideStage::capture||
       stage(true,true,false,false,true,false,false,false,0)!=GuideStage::exportCapture||
       stage(true,true,false,false,true,true,false,false,12)!=GuideStage::next||
       stage(true,true,false,false,true,true,false,false,24)!=GuideStage::finished)return 6;
    std::cout<<"PASS: 25 unique gain pairs, EQ travel, schematic clock and wizard transitions\n";
}
