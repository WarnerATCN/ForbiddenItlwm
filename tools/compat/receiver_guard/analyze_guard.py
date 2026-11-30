#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Summarize fixed receiver guard/start events without peer data or raw messages."""
from pathlib import Path
from datetime import datetime
import argparse,json,re
STAMP=re.compile(r'^(\d{4}-\d\d-\d\d[ T]\d\d:\d\d:\d\d\.\d+)')
ACTOR=re.compile(r'\bsharingd\[(\d+):([0-9a-fA-F]+)\]')
REASONS={'screen_or_discovery','wireless','bluetooth','presence_empty','address_nil'}
def analyze(lines):
 events=[]
 for index,line in enumerate(lines):
  stamp,actor=STAMP.search(line),ACTOR.search(line)
  if not stamp or not actor:continue
  reason=re.search(r'CodexAirDropGuard_v1 reject=(\w+)',line)
  kind=None
  if reason and reason[1] in REASONS:kind='guard-reject'
  elif 'Ignoring Bonjour Server Start' in line:kind='original-start-ignored'
  elif 'Starting AirDrop Bonjour Server' in line:kind='legacy-server-start'
  elif 'AirDrop Bonjour server ready' in line:kind='legacy-server-ready'
  elif 'Stopping AirDrop Bonjour Server' in line:kind='legacy-server-stop'
  if kind:events.append((datetime.fromisoformat(stamp[1]),index,actor.groups(),kind,reason[1] if kind=='guard-reject' else None))
 events.sort(key=lambda x:(x[0],x[1]));pending={};rejections={k:0 for k in sorted(REASONS)};rows=[];counts={};matched=0;unknown=0
 for at,_,actor,kind,reason in events:
  counts[kind]=counts.get(kind,0)+1;row={'at':at.isoformat(timespec='milliseconds'),'pid':actor[0],'event':kind}
  if kind=='guard-reject':rejections[reason]+=1;pending[actor]=(at,reason);row['reason']=reason
  elif kind=='original-start-ignored':
   previous=pending.pop(actor,None)
   if previous is not None and 0<=(at-previous[0]).total_seconds()<=.1:
    row['precedingSameThreadReason']=previous[1];row['secondsAfterReason']=(at-previous[0]).total_seconds();matched+=1
   else:unknown+=1;row['precedingSameThreadReason']=None
  rows.append(row)
 return {'fixedReasonCounts':rejections,'eventCounts':counts,'sameThreadStartIgnoresWithReason':matched,'unattributedStartIgnores':unknown,'events':rows,'limitations':['No peer identities, names, addresses, content or original messages emitted.','Same-thread100ms correlation is not a substitute for exact predicate/control-flow review.','Missing reason logs do not identify a failing condition; confirm current-PID installation and log coverage.','Server ready/listener existence does not prove mutual UI visibility or successful file reception.','No observed rejection during a bounded window does not establish permanent repair.']}
def main():
 p=argparse.ArgumentParser();p.add_argument('logs',nargs='+',type=Path);p.add_argument('--out',type=Path);a=p.parse_args()
 result={'files':[{'path':str(f),'result':analyze(f.read_text(errors='replace').splitlines())} for f in a.logs]}
 text=json.dumps(result,indent=2)+'\n'
 if a.out:a.out.write_text(text)
 else:print(text,end='')
if __name__=='__main__':main()
