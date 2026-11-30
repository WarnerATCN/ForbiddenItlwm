// SPDX-License-Identifier: GPL-3.0-only
// Read-only structural metadata. No identity bytes are retained or changed.
#pragma once
#include <stdint.h>
#include <stddef.h>
namespace BTLEAdv {
enum class AdvertisementShape:uint8_t {
    Unknown=0, Invalid=1, Fragment=2, NoAppleManufacturer=3,
    AppleWithoutAirDrop=4, AppleWithAirDrop=5, UnsupportedAirDrop=6
};
inline AdvertisementShape advertisementShape(const uint8_t*p,size_t captured,size_t transport){
    if(!p||captured<3||p[0]!=0x37||p[1]!=0x20)return AdvertisementShape::Unknown;
    if(transport<7||transport>258||captured>transport||size_t(p[2])+3!=transport)return AdvertisementShape::Invalid;
    if(captured!=transport)return AdvertisementShape::Unknown;
    if(size_t(p[6])+7!=transport||p[4]>4||p[5]>1)return AdvertisementShape::Invalid;
    // Never interpret a continuation/first/last fragment as a complete AD list.
    if(p[4]!=3)return AdvertisementShape::Fragment;
    bool apple=false,drop=false,unsupported=false;
    for(size_t at=7;at<transport;){
        const size_t count=p[at];
        if(!count){
            for(size_t i=at;i<transport;++i)if(p[i])return AdvertisementShape::Invalid;
            break;
        }
        if(count>transport-at-1)return AdvertisementShape::Invalid;
        const size_t end=at+1+count;
        if(p[at+1]==0xff){
            if(count<3)return AdvertisementShape::Invalid;
            if(p[at+2]==0x4c&&p[at+3]==0){
                apple=true;
                for(size_t pos=at+4;pos<end;){
                    if(end-pos<2||size_t(p[pos+1])>end-pos-2)return AdvertisementShape::Invalid;
                    if(p[pos]==5){if(drop||p[pos+1]!=18)unsupported=true;drop=true;}
                    pos+=size_t(p[pos+1])+2;
                }
            }
        }
        at=end;
    }
    if(unsupported)return AdvertisementShape::UnsupportedAirDrop;
    if(drop)return AdvertisementShape::AppleWithAirDrop;
    return apple?AdvertisementShape::AppleWithoutAirDrop:AdvertisementShape::NoAppleManufacturer;
}
}
