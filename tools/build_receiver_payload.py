#!/usr/bin/env python3
"""Build/test compact receiver payload in isolation; check header by default."""
from pathlib import Path
import argparse,hashlib,re,subprocess,sys,tempfile
ROOT=Path(__file__).resolve().parents[1]
SOURCE=ROOT/'tools/compat/receiver_refine'
HEADER=ROOT/'BTLEAdvFixup/BTLEAdvReceiverPayload.hpp'

def main():
 p=argparse.ArgumentParser(description=__doc__)
 p.add_argument('--write-header',action='store_true',help='update generated header only after fixtures pass')
 p.add_argument('--text-tail-fixture',action='store_true',help='offline relocated-payload ABI fixture only; never updates the kernel header')
 p.add_argument('--tail-payload',action='store_true',help='verify the generated tail-delivery header at the audited text-tail address')
 p.add_argument('--trace-payload',action='store_true',help='verify the private-map trace header; fixed public outcome messages only')
 p.add_argument('--identity-payload',action='store_true',help='verify UUID-only presence key payload; contact callers unchanged')
 args=p.parse_args()
 if (args.tail_payload or args.trace_payload or args.identity_payload) and args.text_tail_fixture:p.error('choose either fixture-only or tail-header verification')
 if sum((args.tail_payload,args.trace_payload,args.identity_payload))>1:p.error('choose one generated header')
 header_path=ROOT/'BTLEAdvFixup/BTLEAdvReceiverIdentityPayload.hpp' if args.identity_payload else ROOT/'BTLEAdvFixup/BTLEAdvReceiverTracePayload.hpp' if args.trace_payload else ROOT/'BTLEAdvFixup/BTLEAdvReceiverTailPayload.hpp' if args.tail_payload else HEADER
 symbol='kReceiverIdentityPayload[] = {' if args.identity_payload else 'kReceiverTracePayload[] = {' if args.trace_payload else 'kReceiverTailPayload[] = {' if args.tail_payload else 'kReceiverPayload[] = {'
 if args.text_tail_fixture and args.write_header:p.error('text-tail fixture cannot update the kernel header')
 base=0x7698d0 if (args.text_tail_fixture or args.tail_payload or args.trace_payload or args.identity_payload) else 0x3ce0
 policy=['-DRECEIVER_IDENTITY_ONLY='+str(int(args.identity_payload))]
 defines=['-DRECEIVER_PAYLOAD_BASE='+hex(base),'-DRECEIVER_MEMBERSHIP_TRACE='+str(int(args.trace_payload or args.identity_payload)),*policy]
 with tempfile.TemporaryDirectory(prefix='receiver-payload-') as directory:
  work=Path(directory)
  def run(command):subprocess.run([str(x) for x in command],cwd=work,check=True)
  run(['xcrun','swiftc','-sanitize=address','-parse-as-library','-emit-library',SOURCE/'InlineData.swift','-o',work/'inline-fixture.dylib'])
  common=['xcrun','clang++','-arch','x86_64','-std=c++17','-Wall','-Wextra','-Werror','-Wno-cast-function-type-mismatch','-fsanitize=address,undefined',*policy]
  for name in ('ScopedKeyFixture','FactoryFixture'):
   suffix='.cpp' if name=='ScopedKeyFixture' else '.mm'
   run(common+[SOURCE/(name+suffix),work/'inline-fixture.dylib','-framework','Foundation','-o',work/name])
   run([work/name])
  run(['xcrun','clang++','-arch','x86_64','-std=c++17','-Oz','-fno-exceptions','-fno-rtti','-fno-stack-protector','-fno-asynchronous-unwind-tables',*policy,'-c',SOURCE/'ScopedFactory.cpp','-o',work/'compact-factory.o'])
  undefined=subprocess.check_output(['nm','-u',str(work/'compact-factory.o')],text=True)
  if undefined.strip():raise RuntimeError('unexpected external factory dependency: '+undefined)
  run([sys.executable,SOURCE/'extract_text.py',work/'compact-factory.o',work/'compact-factory.bin'])
  run(['xcrun','clang','-arch','x86_64',*defines,'-c',SOURCE/'Payload.S','-o',work/'payload.o'])
  run([sys.executable,SOURCE/'extract_text.py',work/'payload.o',work/'payload.bin'])
  run(common+defines+[SOURCE/'PayloadFixture.mm',SOURCE/'Invoke.S',work/'inline-fixture.dylib','-framework','Foundation','-o',work/'PayloadFixture'])
  run([work/'PayloadFixture',work/'payload.bin'])
  data=(work/'payload.bin').read_bytes()
  if not data or len(data)>(1024 if args.trace_payload or args.identity_payload else 496):raise RuntimeError('payload exceeds verified padding')
  if args.text_tail_fixture:
   print(f'Text-tail offline fixture passed: base={base:#x}, {len(data)} bytes, SHA256 {hashlib.sha256(data).hexdigest()}; NOT a kernel delivery or prefault validation; no install')
   return
  if not header_path.exists() and args.identity_payload and args.write_header:
   header='// SPDX-License-Identifier: MIT\n// Generated UUID-only presence payload; authentication callers unchanged.\n#pragma once\n#include <stdint.h>\nnamespace BTLEAdv {\nstatic constexpr uint8_t '+symbol+'\n};\n}\n'
  else:header=header_path.read_text()
  old=header.split(symbol,1)[1].split('};',1)[0]
  existing=bytes(int(v,16) for v in re.findall(r'0x([0-9a-fA-F]{2})',old))
  if args.write_header:
   body='\n'+'\n'.join('    '+','.join('0x%02x'%b for b in data[i:i+16])+',' for i in range(0,len(data),16))+'\n'
   header_path.write_text(header.replace(symbol+old,symbol+body,1))
  elif existing!=data:raise RuntimeError('generated payload differs from kernel header; inspect compiler/source changes')
  print(f'Payload verified: {len(data)} bytes; SHA256 {hashlib.sha256(data).hexdigest()}; system untouched')
if __name__=='__main__':main()
