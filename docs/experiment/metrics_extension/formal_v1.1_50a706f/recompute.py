"""Reproduce v1.1 formal metrics from raw CSTAT and verify against archived CSV."""
import csv,json,re,statistics,collections,math
from pathlib import Path
HERE=Path(__file__).resolve().parent
RAW=HERE.parent.parent/'raw_data'/HERE.name
BASE='50a706f05f364459bce8ec29e02aeaf5265e851b'
FROZEN='5fe96b93d46482ca403578c80e006c8e3ef46b3b'
EXPECTED={
'01_rr_formal':('rr',0,['cpu 4 500','io 4 8','mixed 160 24']),
'02_mfq_formal':('mfq',0,['cpu 4 500','io 4 8','mixed 160 24']),
'03_mfq_innovation':('mfq',0,['fair 4 100 0','weight 0 10 1000','yieldgame 300']),
'04_mfq_checked_stress':('mfq',1,['fair 44 100 0','fair 47 150 0'])}
def read_csv(p):
 with p.open(encoding='utf-8-sig',newline='') as f:return list(csv.DictReader(f))
def write_csv(p,rows):
 with p.open('w',encoding='utf-8-sig',newline='') as f:
  w=csv.DictWriter(f,fieldnames=list(rows[0]));w.writeheader();w.writerows(rows)
def jain(xs):
 return sum(xs)**2/(len(xs)*sum(x*x for x in xs)) if any(xs) else None
def close(actual,expected,tol=0.000001):
 assert abs(actual-float(expected))<=tol,(actual,expected)
def main():
 runs=[];workers_all=[];hashes=set()
 batch=json.loads((HERE/'batch_summary.json').read_text())
 assert {x['suite'] for x in batch}==set(EXPECTED) and all(x['returncode']==0 for x in batch)
 for suite,(sched,check,cases) in EXPECTED.items():
  d=HERE/suite
  m=json.loads((d/'manifest.json').read_text());s=json.loads((d/'summary.json').read_text())
  assert m['base_commit']==BASE and m['frozen_source_commit']==FROZEN and m['overlay']==[]
  assert m['scheduler']==sched and m['mfq_check']==check and m['mfq_trace']==0 and m['cpus']==1 and m['rounds']==5
  assert s['state']=='PASS' and m['cases']==cases*5 and s['manifest']==m
  assert [x['case'] for x in s['cases']]==m['cases']
  hashes.add(m['sha256']['source.tar'])
  old_w=read_csv(d/'schedbench_worker_metrics.csv');old_r=read_csv(d/'schedbench_run_summary.csv')
  assert len(old_r)==len(s['cases'])
  assert {x['file'] for x in old_w}=={x['log'] for x in s['cases']}
  assert {x['file'] for x in old_r}=={x['log'] for x in s['cases']}
  seen=collections.Counter()
  for c in s['cases']:
   case=c['case'];seen[case]+=1;round_no=seen[case];scenario=case.split()[0]
   assert c['state']=='VALIDATED'
   txt=(RAW/suite/c['log']).read_bytes().decode('utf-8','replace').replace('\x00','')
   assert (f'[sched] Using scheduler: '+ ('Round-Robin (RR)' if sched=='rr' else 'Multi-Level Feedback Queue (MFQ)')) in txt
   assert re.search(r'Platform HART Count\s*:\s*1\b',txt)
   assert ('[sched] MFQ queue checks enabled' in txt)==bool(check)
   assert not re.search(r'panic:|mfq check:|unexpected scause',txt,re.I)
   assert 'hart 0 init done' in txt
   assert len(re.findall(r'SBENCH START scenario=',txt))==1
   assert ('-> / $ schedbench '+case) in txt
   matches=re.findall(r'SBENCH RESULT scenario=(\w+)[^\r\n]*?status=(\w+) elapsed_ticks=(\d+)',txt)
   assert len(matches)==1 and matches[0][:2]==(scenario,'PASS')
   elapsed=int(matches[0][2]);assert elapsed>0
   declared=re.findall(r'SBENCH WORKER pid=(\d+) role=(\S+) nice=(-?\d+)',txt)
   expected_n=4 if scenario=='mixed' else 2 if scenario in ('weight','yieldgame') else int(case.split()[1])
   assert len(declared)==expected_n and len({x[0] for x in declared})==expected_n
   roles_expected={'mixed':{'long':1,'short':3},'weight':{'nice_lo':1,'nice_hi':1},'yieldgame':{'yielder':1,'cpu':1}}.get(scenario,{'worker':expected_n})
   assert collections.Counter(role for _,role,_ in declared)==roles_expected
   assert all(int(nice)==(10 if scenario=='weight' and role=='nice_hi' else 0) for _,role,nice in declared)
   stats={}
   for line in re.findall(r'^CSTAT pid=.*$',txt,re.M):
    f=dict(re.findall(r'(\w+)=(\S+)',line));assert f['pid'] not in stats;stats[f['pid']]=f
   prev=[r for r in old_w if r['file']==c['log']];assert len(prev)==expected_n
   old={r['pid']:r for r in prev};assert set(old)=={x[0] for x in declared}
   wr=[]
   for pid,role,nice in declared:
    a=stats[pid]; b=old[pid];assert a['name']=='schedbench' and b['role']==role and b['nice']==nice
    values={k:int(a[k]) for k in ('wait','response','turnaround','cpu','dispatches')}
    assert all(v>=0 for v in values.values())
    for k,v in values.items():assert v==int(b[k])
    wr.append(dict(suite=suite,scheduler=sched,case=case,round=round_no,file=c['log'],pid=int(pid),role=role,nice=int(nice),**values))
   total=sum(x['cpu'] for x in wr)
   for a in wr:
    share=a['cpu']/total if total else None
    a['cpu_share']=share if share is not None else ''
    if share is not None:close(share,old[str(a['pid'])]['cpu_share'],0.000051)
   workers_all.extend(wr)
   row=dict(suite=suite,scheduler=sched,case=case,round=round_no,file=c['log'],mfq_check=check,workers=expected_n,elapsed_ticks=elapsed)
   for k in ('wait','response','turnaround','cpu','dispatches'):row['mean_'+k]=statistics.mean(x[k] for x in wr)
   row['p95_response']=sorted(x['response'] for x in wr)[math.ceil(.95*expected_n)-1]
   row['throughput_workers_per_tick']=expected_n/elapsed
   row['jain_cpu']=jain([a['cpu'] for a in wr]) if scenario in ('cpu','fair','weight','yieldgame') else None
   row['jain_weight_normalized']=jain([a['cpu']/round(1024*1.25**(-a['nice'])) for a in wr]) if scenario in ('fair','weight') else None
   roles={a['role']:a for a in wr}
   row['weight_lo_share']=roles['nice_lo']['cpu_share'] if scenario=='weight' else None
   row['weight_ratio']=roles['nice_lo']['cpu']/roles['nice_hi']['cpu'] if scenario=='weight' and roles['nice_hi']['cpu'] else None
   row['weight_lo_error_pp']=(row['weight_lo_share']-1024/(1024+110))*100 if scenario=='weight' else None
   row['yielder_share']=roles['yielder']['cpu_share'] if scenario=='yieldgame' else None
   row['yielder_dispatches']=roles['yielder']['dispatches'] if scenario=='yieldgame' else None
   row['cpu_worker_dispatches']=roles['cpu']['dispatches'] if scenario=='yieldgame' else None
   for role in ('short','long'):
    selected=[a for a in wr if a['role']==role]
    for k in ('wait','response','turnaround','dispatches'):
     row[f'{role}_mean_{k}']=statistics.mean(a[k] for a in selected) if selected else None
   oldrow=next(a for a in old_r if a['file']==c['log'])
   assert int(oldrow['workers'])==expected_n and int(oldrow['expected_workers'])==expected_n and int(oldrow['elapsed_ticks'])==elapsed
   for k in ['mean_wait','mean_response','mean_turnaround','mean_cpu','mean_dispatches']:close(row[k],oldrow[k],0.00501)
   for k in ['p95_response','throughput_workers_per_tick','jain_cpu','jain_weight_normalized','weight_lo_share','weight_lo_error_pp']:
    if oldrow[k]!='':close(row[k],oldrow[k],0.0000011)
   runs.append(row)
  assert set(seen.values())=={5}
 assert len(hashes)==1 and len(runs)==55 and len(workers_all)==615
 write_csv(HERE/'independent_worker_metrics.csv',workers_all)
 write_csv(HERE/'independent_run_metrics.csv',runs)
 groups=collections.defaultdict(list)
 for r in runs:groups[(r['suite'],r['scheduler'],r['case'])].append(r)
 metrics=list(runs[0])[7:]
 agg=[]
 for (suite,sched,case),rr in groups.items():
  row=dict(suite=suite,scheduler=sched,case=case,n=len(rr))
  for k in metrics:
   vals=[r[k] for r in rr if r[k] is not None]
   row[k+'_mean']=statistics.mean(vals) if vals else None
   row[k+'_sd']=statistics.stdev(vals) if len(vals)>1 else None
  agg.append(row)
 write_csv(HERE/'five_round_summary.csv',agg)
 rr={r['case']:r for r in agg if r['suite']=='01_rr_formal'}
 mfq={r['case']:r for r in agg if r['suite']=='02_mfq_formal'}
 cmp=[]
 for case in rr:
  for k in ['mean_wait','mean_response','mean_turnaround','mean_dispatches','p95_response','throughput_workers_per_tick','jain_cpu','short_mean_wait','short_mean_response','short_mean_turnaround','short_mean_dispatches','long_mean_wait','long_mean_response','long_mean_turnaround','long_mean_dispatches']:
   a=rr[case][k+'_mean'];b=mfq[case][k+'_mean']
   if a is None or b is None:continue
   cmp.append(dict(case=case,metric=k,rr_mean=a,rr_sd=rr[case][k+'_sd'],mfq_mean=b,mfq_sd=mfq[case][k+'_sd'],mfq_minus_rr=b-a,change_pct=(b-a)/a*100 if a else None))
 write_csv(HERE/'rr_mfq_comparison.csv',cmp)
 print('55/55 runs; 615/615 worker records; 11 groups x 5 rounds independently verified.')
 print('Source tar SHA256:',next(iter(hashes)))
if __name__=='__main__':main()
