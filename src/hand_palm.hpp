#pragma once
namespace HandPalm {
// Glacier stores local fingers (+X) in the last row and palm normal (+Z)
// in the first. Both storage and rendering must use the solved palm centre.
template<class Vec>Vec Center(const float basis[9],const float position[3],float units=1){
    return {position[0]/units+basis[6]*.04f+basis[0]*.018f,
        position[1]/units+basis[7]*.04f+basis[1]*.018f,
        position[2]/units+basis[8]*.04f+basis[2]*.018f};
}
}
