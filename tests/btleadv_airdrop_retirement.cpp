// SPDX-License-Identifier: GPL-3.0-only
#include <BTLEAdvAirDropRetirement.hpp>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
using namespace BTLEAdv;
static std::vector<uint8_t> manufacturer(const std::vector<uint8_t>&tail){std::vector<uint8_t> v{uint8_t(tail.size()+3),0xff,0x4c,0};v.insert(v.end(),tail.begin(),tail.end());return v;}
int main(){
 std::vector<uint8_t> drop{5,18};for(unsigned i=0;i<18;++i)drop.push_back(uint8_t(i));
 const std::vector<uint8_t> nearby{0x10,5,1,2,3,4,5},flags{2,1,6};
 auto payload=drop;payload.insert(payload.end(),nearby.begin(),nearby.end());auto ad=manufacturer(payload);auto original=flags;original.insert(original.end(),ad.begin(),ad.end());original.insert(original.end(),{3,9,'x','y',0,0});
 auto expected=flags;auto keep=manufacturer(nearby);expected.insert(expected.end(),keep.begin(),keep.end());expected.insert(expected.end(),{3,9,'x','y',0,0});
 uint8_t out[251];memset(out,0xcc,sizeof(out));size_t n=999;const auto copy=original;
 assert(buildAirDropRetirement(original.data(),original.size(),out,sizeof(out),n)==RetirementDataResult::Ready);
 assert(n==expected.size()&&!memcmp(out,expected.data(),n)&&original==copy&&out[n]==0xcc);
 // In-place output is safe; no unrelated AD fields are changed.
 auto alias=original;n=0;assert(buildAirDropRetirement(alias.data(),alias.size(),alias.data(),alias.size(),n)==RetirementDataResult::Ready);assert(n==expected.size()&&!memcmp(alias.data(),expected.data(),n));
 auto only=manufacturer(drop);n=999;assert(buildAirDropRetirement(only.data(),only.size(),out,sizeof(out),n)==RetirementDataResult::Ready&&n==4);
 const uint8_t companyOnly[]={3,0xff,0x4c,0};assert(!memcmp(out,companyOnly,4));
 auto no=manufacturer(nearby);memset(out,0xcc,sizeof(out));n=999;assert(buildAirDropRetirement(no.data(),no.size(),out,sizeof(out),n)==RetirementDataResult::NoAirDrop&&n==999&&out[0]==0xcc);
 // Failure is transactional: output and reported length retain caller values.
 for(size_t cap=0;cap<expected.size();++cap){n=999;memset(out,0xcc,sizeof(out));assert(buildAirDropRetirement(original.data(),original.size(),out,cap,n)==RetirementDataResult::Capacity);assert(n==999&&out[0]==0xcc);}
 auto dup=drop;dup.insert(dup.end(),drop.begin(),drop.end());auto ambiguous=manufacturer(dup);n=999;assert(buildAirDropRetirement(ambiguous.data(),ambiguous.size(),out,sizeof(out),n)==RetirementDataResult::Unsupported&&n==999);
 auto unknown=drop;unknown[1]=17;unknown.pop_back();auto future=manufacturer(unknown);n=999;assert(buildAirDropRetirement(future.data(),future.size(),out,sizeof(out),n)==RetirementDataResult::Unsupported&&n==999);
 uint32_t random=0x735ae1;unsigned ready=0;
 for(unsigned trial=0;trial<20000;++trial){
  random=random*1664525+1013904223;size_t len=random%252;uint8_t data[251];for(size_t i=0;i<len;++i){random=random*1664525+1013904223;data[i]=uint8_t(random>>24);}
  uint8_t before[251];memcpy(before,data,len);memset(out,0xcc,sizeof(out));n=999;auto result=buildAirDropRetirement(data,len,out,sizeof(out),n);assert(!memcmp(data,before,len));
  if(result==RetirementDataResult::Ready){++ready;assert(n<=len);}else{assert(n==999);for(uint8_t value:out)assert(value==0xcc);}
 }
 assert(!ready);
 puts("Offline AirDrop retirement builder: exact other-data preservation, in-place safety, refusal atomicity, duplicate/future-version rejection,20000 bounded malformed inputs passed; no HCI/addresses changed");
}
