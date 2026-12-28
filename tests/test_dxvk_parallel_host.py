#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Stress the exact generated wake helper with idle/busy consumers and producers.
Not a GPU or DXVK rendering acceptance test; the real DLL is compiled separately.
"""
from pathlib import Path
import subprocess,tempfile,sys
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'tools'))
from dxvk_parallel import patch
def main():
    import argparse,shutil
    p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);a=p.parse_args()
    with tempfile.TemporaryDirectory() as name:
        tmp=Path(name);src=tmp/'src';(src/'src/dxvk').mkdir(parents=True)
        for n in ('dxvk_cs.cpp','dxvk_cs.h'):shutil.copy2(a.source/'src/dxvk'/n,src/'src/dxvk'/n)
        patch(src);header=(src/'src/dxvk/dxvk_cs.h').read_text();helper=header.split('    bool queueWakeNeeded() {',1)[1].split('\n    }',1)[0]
        code=r'''
#include <cassert>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>
struct Queue {
 std::mutex m_mutex;std::condition_variable m_condOnAdd;bool m_coalesceWake,m_waiting=false,m_traceWake=false;unsigned long m_notifications=0,m_suppressed=0;
 std::deque<unsigned> q;bool stopped=false;unsigned long count=0;std::vector<unsigned> last;
 bool queueWakeNeeded(){HELPER
 }
 void submit(unsigned id,unsigned sequence){bool wake=false;{std::unique_lock<std::mutex> lock(m_mutex);q.push_back((id<<24)|sequence);wake=queueWakeNeeded();}if(wake)m_condOnAdd.notify_one();}
 void run(){for(;;){std::deque<unsigned> local;{std::unique_lock<std::mutex> lock(m_mutex);auto pred=[&]{return !q.empty()||stopped;};if(!pred()){m_waiting=true;m_condOnAdd.wait(lock,pred);m_waiting=false;}if(q.empty()&&stopped)return;local.swap(q);}for(unsigned value:local){unsigned id=value>>24,sequence=value&0xffffff;assert(sequence==last[id]++);count++;}}}
};
int main(){for(bool trace:{false,true})for(bool on:{false,true})for(unsigned producers:{1u,4u}){
 Queue q;q.m_coalesceWake=on;q.m_traceWake=trace;q.last.resize(producers);std::thread consumer([&]{q.run();});std::vector<std::thread> threads;
 for(unsigned i=0;i<producers;i++)threads.emplace_back([&,i]{for(unsigned s=0;s<100000;s++){q.submit(i,s);if(!(s%17))std::this_thread::yield();}});
 for(auto& t:threads)t.join();{std::unique_lock<std::mutex> lock(q.m_mutex);q.stopped=true;}q.m_condOnAdd.notify_one();consumer.join();assert(q.count==producers*100000ul);if(trace){assert(!on||q.m_suppressed>0);}else{assert(!q.m_notifications&&!q.m_suppressed);}
 }
}
'''.replace('HELPER',helper)
        f=tmp/'check.cpp';f.write_text(code);exe=tmp/'check';subprocess.run(['g++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-Wno-misleading-indentation','-fsanitize=address,undefined','-fno-omit-frame-pointer',str(f),'-pthread','-o',str(exe)],check=True);subprocess.run([str(exe)],check=True,timeout=60)
        print('PASS: actual generated queue wake helper, off/on, idle/busy, 1/4 producers, FIFO, no missed wake/stop across 2,000,000 chunks; host only')
if __name__=='__main__':main()
