#!/usr/bin/env python3
"""Build and validate exact-layout receiver guard observation; never install."""
from pathlib import Path
import argparse,hashlib,struct,subprocess,tempfile,sys
R=Path(__file__).resolve().parents[1];S=R/'tools/compat/receiver_guard';H=R/'BTLEAdvFixup/BTLEAdvReceiverGuardPayload.hpp'
def main():
 p=argparse.ArgumentParser();p.add_argument('--write-header',action='store_true');a=p.parse_args()
 with tempfile.TemporaryDirectory(prefix='receiver-guard-') as directory:
  d=Path(directory)
  def run(args):subprocess.run([str(x) for x in args],cwd=d,check=True)
  run(['xcrun','clang','-arch','x86_64','-c',S/'GuardTrace.S','-o',d/'trace.o'])
  run([sys.executable,R/'tools/compat/receiver_refine/extract_text.py',d/'trace.o',d/'trace.bin'])
  payload=(d/'trace.bin').read_bytes();assert 20<len(payload)<=768
  specs=[]
  for i,(at,original) in enumerate([(0x417607,'0f85b5000000'),(0x41761e,'0f849e000000'),(0x417635,'0f8487000000')]):
   before=bytes.fromhex(original);stub=struct.unpack_from('<I',payload,4*i)[0];assert 20<=stub<len(payload)
   after=before[:2]+struct.pack('<i',0x769d00+stub-at-6);assert at+6+struct.unpack_from('<i',before,2)[0]==0x4176c2
   specs.append((at&4095,before,after))
  reject,accepted=struct.unpack_from('<II',payload,12);at=0x417664;before=bytes.fromhex('745f49be00000000000000ff')
  after=b'\x75\x05\xe9'+struct.pack('<i',0x769d00+reject-at-7)+b'\xe9'+struct.pack('<i',0x769d00+accepted-at-12)
  assert payload[accepted:accepted+10]==before[2:]
  assert 0x769d00+accepted+15+struct.unpack_from('<i',payload,accepted+11)[0]==0x417670
  specs.append((at&4095,before,after))
  # Observe original nil-address rejection; replay the original Data bridge on
  # the accepted path with its original outputs and continuation.
  reject,accepted=struct.unpack_from('<II',payload,20);at=0x41768a;before=bytes.fromhex('74284989c44889c7e835bb2100')
  after=b'\x75\x05\xe9'+struct.pack('<i',0x769d00+reject-at-7)+b'\xe9'+struct.pack('<i',0x769d00+accepted-at-12)+b'\x90'
  assert payload[accepted:accepted+6]==before[2:8]
  assert 0x769d00+accepted+11+struct.unpack_from('<i',payload,accepted+7)[0]==0x6331cc
  assert 0x769d00+accepted+16+struct.unpack_from('<i',payload,accepted+12)[0]==0x417697
  specs.append((at&4095,before,after))
  raw=b''.join(struct.pack('<HB',off,len(before))+before.ljust(16,b'\0')+after.ljust(16,b'\0')+b'\0' for off,before,after in specs);(d/'sites.bin').write_bytes(raw)
  common=['xcrun','clang++','-arch','x86_64','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(R/'BTLEAdvFixup')]
  run(common+[S/'GuardFixture.cpp',S/'Invoke.S','-o',d/'mapped']);run([d/'mapped',d/'trace.bin',d/'sites.bin'])
  run(common+[S/'GuardTransactionFixture.cpp','-o',d/'transaction']);run([d/'transaction',d/'trace.bin',d/'sites.bin'])
  body='// SPDX-License-Identifier: MIT\n// Generated after original branch/Data-bridge replay and rollback fixtures pass.\n#pragma once\n#include "BTLEAdvReceiverGuardTrace.hpp"\nnamespace BTLEAdv {\nstatic constexpr uint8_t kReceiverGuardPayload[]={\n'
  body+=''.join('    '+','.join(hex(x) for x in payload[i:i+16])+',\n' for i in range(0,len(payload),16))+'};\nstatic constexpr ReceiverGuardSite kReceiverGuardSites[]={\n'
  for off,before,after in specs:body+='    {'+hex(off)+','+str(len(before))+',{'+','.join(hex(x) for x in before)+'},{'+','.join(hex(x) for x in after)+'}},\n'
  body+='};\n}\n'
  if a.write_header:H.write_text(body)
  else:assert H.read_text()==body,'Generated guard header differs'
  print('Guard payload verified:',len(payload),'bytes SHA256',hashlib.sha256(payload).hexdigest(),'; no system/runtime changes')
if __name__=='__main__':main()
