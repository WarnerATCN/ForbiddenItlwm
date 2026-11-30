// SPDX-License-Identifier: GPL-3.0-only
#include <BTLEAdvCommandTrace.hpp>
#include <cassert>
#include <cstring>
#include <cstdio>
#include <vector>
using namespace BTLEAdv;
using Shape=AdvertisementShape;
static std::vector<uint8_t> command(std::vector<uint8_t> ad){
    std::vector<uint8_t> p{0x37,0x20,uint8_t(ad.size()+4),2,3,1,uint8_t(ad.size())};
    p.insert(p.end(),ad.begin(),ad.end());return p;
}
static Shape shape(const std::vector<uint8_t>&p){return advertisementShape(p.data(),p.size(),p.size());}
int main(){
    auto flags=command({2,1,6});assert(shape(flags)==Shape::NoAppleManufacturer);
    auto absent=command({2,1,6,3,0xff,0x4c,0});assert(shape(absent)==Shape::AppleWithoutAirDrop);
    auto ordinary=command({2,1,6,9,0xff,0x4c,0,9,1,7,22,1,8});assert(shape(ordinary)==Shape::AppleWithoutAirDrop);
    std::vector<uint8_t> data{2,1,6,23,0xff,0x4c,0,5,18};data.resize(27,0xa5);
    const auto present=command(data);assert(present.size()>32&&shape(present)==Shape::AppleWithAirDrop);
    // Every prefix, including a fully seen AirDrop TLV followed by unseen data,
    // stays unknown. A 32-byte USB prefix cannot prove a complete advertisement.
    for(size_t n=0;n<present.size();++n)assert(advertisementShape(present.data(),n,present.size())==Shape::Unknown);
    for(uint8_t operation:{0,1,2,4}){auto p=present;p[4]=operation;assert(shape(p)==Shape::Fragment);}
    // Unsupported length with otherwise valid bounds, without relying on version bytes.
    data={22,0xff,0x4c,0,5,17};data.resize(23,0);assert(shape(command(data))==Shape::UnsupportedAirDrop);
    data={43,0xff,0x4c,0,5,18};data.resize(24,0);data.insert(data.end(),{5,18});data.resize(44,0);
    assert(shape(command(data))==Shape::UnsupportedAirDrop);
    for(auto ad:std::vector<std::vector<uint8_t>>{{4,0xff,0x4c},{2,0xff,0x4c},{4,0xff,0x4c,0,5},{5,0xff,0x4c,0,5,18},{0,1}})
        assert(shape(command(ad))==Shape::Invalid);
    assert(shape(command({}))==Shape::NoAppleManufacturer);
    assert(shape(command({0,0,0}))==Shape::NoAppleManufacturer);
    assert(shape(command({3,0xff,1,2}))==Shape::NoAppleManufacturer);
    // Structural classification is only on the actual Sent record. Acceptance
    // remains independently attributed, with no success inferred from structure.
    CommandTrace trace{};noteCommandSent(trace,present.data(),present.size(),present.size(),CommandOrigin::System,1,100);
    const uint8_t fail[]={0x0e,4,1,0x37,0x20,0x0c};noteCommandEvents(trace,fail,sizeof(fail),1,200);
    CommandTraceSnapshot snap{};snapshotCommands(trace,snap);assert(snap.count==2);
    assert(snap.records[0].adShape==uint8_t(Shape::AppleWithAirDrop)&&snap.records[1].adShape==0&&snap.records[1].status==0x0c);
    uint32_t seed=42;uint8_t bytes[258],copy[258];
    for(unsigned trial=0;trial<20000;++trial){
        seed=seed*1664525+1013904223;const size_t n=seed%259;
        for(size_t i=0;i<n;++i){seed=seed*1664525+1013904223;bytes[i]=uint8_t(seed>>24);}
        if(n>=3){bytes[0]=0x37;bytes[1]=0x20;bytes[2]=uint8_t(n-3);}
        memcpy(copy,bytes,n);advertisementShape(bytes,n,n);assert(!memcmp(copy,bytes,n));
    }
    puts("Advertising shape: complete/prefix/fragment distinction, Apple absence/presence, malformed/unsupported data, independent failed ACK,20000 immutable inputs passed");
}
