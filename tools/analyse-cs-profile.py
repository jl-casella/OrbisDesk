#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Summarise inclusive CS scopes. No exclusive CPU or per-frame inference."""
import argparse,hashlib,json,re
from pathlib import Path
PHASES=('chunk_execute','sequence_publish','recycle','consider_flush','format_query','draw','graphics_state','resource_bindings','buffer_copy','command_list_flush','idle')
def analyse(path):
    raw=Path(path).read_bytes();previous={};totals={};identity=[];rejected=[]
    for line_no,line in enumerate(raw.decode('utf-8',errors='replace').splitlines(),1):
        fields=dict(re.findall(r'(\w+)=([^\s]+)',line))
        if 'PWCSIDENT version=1 ' in line:
            identity.append(dict(line=line_no,**fields))
            for key in list(previous):
                if key[0]==fields.get('tid'):del previous[key]
        if 'PWCSCOPE version=1 ' not in line:continue
        try:
            tid=fields['tid'];phase=int(fields['phase']);calls=int(fields['calls']);ns=int(fields['elapsed_ns'])
            if phase not in range(len(PHASES)) or calls<0 or ns<0:raise ValueError('invalid counter')
            key=(tid,phase);old=previous.get(key,(0,0));previous[key]=(calls,ns)
            if calls<old[0] or ns<old[1]:
                rejected.append(dict(line=line_no,reason='counter reset; do not bridge lifetimes'));continue
            total=totals.setdefault(key,dict(tid_decimal=tid,tid_hex=f'{int(tid):04x}',phase=PHASES[phase],calls=0,inclusive_ns=0))
            total['calls']+=calls-old[0];total['inclusive_ns']+=ns-old[1]
        except (KeyError,ValueError) as e:rejected.append(dict(line=line_no,reason=str(e)))
    return dict(schema=1,input=str(path),sha256=hashlib.sha256(raw).hexdigest(),identity=identity,
        scopes=sorted(totals.values(),key=lambda t:t['inclusive_ns'],reverse=True),rejected=rejected,
        limits=['Full-log cumulative scope differences; no exact gameplay time slicing.',
                'Scopes nest and include blocking/scheduling. Do not sum them into exclusive CPU.',
                'Compare actual CPU with PWTHREADPERF and FPS/hitches with matching presentation evidence.',
                'Zero output is unavailable evidence, not zero cost. Numeric TIDs are not stable between runs.'])
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('log',type=Path);p.add_argument('--out',type=Path,required=True);a=p.parse_args()
    a.out.parent.mkdir(parents=True,exist_ok=True);a.out.write_text(json.dumps(analyse(a.log),indent=2)+'\n');print('ANALYSED',a.out)
if __name__=='__main__':main()
