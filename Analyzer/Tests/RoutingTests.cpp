#include "../Source/Routing.h"
#include <iostream>

using namespace analyzer;

int main() {
    float input[]{0.25f, -0.5f};
    float unrelatedInput[]{1.f, 1.f};
    float output[]{3.f, 4.f}, unrelatedOutput[]{5.f, 6.f};

    // Packed one-channel driver buffers (ASIO can expose active channels packed).
    const float* packedIn[]{input}; float* packedOut[]{output};
    if (onlyActiveChannel(packedIn,1)!=input || onlyActiveChannel(packedOut,1)!=output) return 1;

    // Sparse driver buffers: non-first physical channel is the only enabled one.
    const float* sparseIn[]{nullptr,nullptr,input,nullptr};
    float* sparseOut[]{nullptr,nullptr,nullptr,output};
    if (onlyActiveChannel(sparseIn,4)!=input || onlyActiveChannel(sparseOut,4)!=output) return 2;

    // Unexpected second active channel must deny the route, not guess the first/last.
    const float* ambiguousIn[]{input,nullptr,unrelatedInput};
    float* ambiguousOut[]{output,nullptr,unrelatedOutput};
    silenceOutputs(ambiguousOut,3,2);
    if (onlyActiveChannel(ambiguousIn,3) || onlyActiveChannel(ambiguousOut,3)) return 3;
    if (output[0]!=0.f || output[1]!=0.f || unrelatedOutput[0]!=0.f || unrelatedOutput[1]!=0.f) return 4;
    float* empty[]{nullptr,nullptr};
    if (onlyActiveChannel(empty,2) || onlyActiveChannel<float>(nullptr,2)) return 5;

    if (authorizedRoute(false,7,7,48000) ||
        authorizedRoute(true,7,8,48000) ||
        authorizedRoute(true,7,7,0) ||
        !authorizedRoute(true,7,7,48000)) return 6;
    std::cout << "PASS: packed/sparse mono routes, ambiguous-route refusal, output silencing, generation lock\n";
}
