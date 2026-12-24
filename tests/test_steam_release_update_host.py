#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Actual updater functions with fake HTTP; no network or console acceptance."""
import argparse
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--playden-source', type=Path, default=ROOT / 'upstream/playden-ps5')
p.add_argument('--state-source', type=Path, default=ROOT / 'native/steam/steam_bigpicture_state.inc.cpp')
p.add_argument('--case', choices=('all', 'ownership'), default='all')
a = p.parse_args()
source = a.state_source.read_text()

def section(begin, end):
    return source[source.index(begin):source.index(end, source.index(begin))]

code = r'''
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cctype>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <pthread.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>
#include "steam/backend/json.h"
#define ORBIS_DIR "."
static std::map<std::string,std::string> files;
static bool write_ok=true;
bool ReadAll(const std::string& path,std::string* value,int*) {auto i=files.find(path);if(i==files.end())return false;*value=i->second;return true;}
bool WriteText(const std::string& path,const std::string& value,int) {if(!write_ok)return false;files[path]=value;return true;}
__attribute__((noinline)) void note(const char* format,...) {char text[1024];va_list args;va_start(args,format);vsnprintf(text,sizeof(text),format,args);va_end(args);}
void steam_ui_poke() {}
extern "C" const char* pw_hw_app_version() {return "07.00";}
static int dev_build=0;
extern "C" int pw_hw_dev_build() {return dev_build;}
namespace steam {
namespace json = playden::steam::json;
struct HttpResponse {int status_code=200;std::vector<unsigned char> body;std::vector<std::pair<std::string,std::string>> headers;bool ok()const{return status_code==200;}};
struct HttpRequest {std::string url;int timeout_ms=0;std::size_t max_response_bytes=0;std::vector<std::pair<std::string,std::string>> headers;};
static std::vector<std::string> pages,requests;
static int fail_page=0;
struct HttpClient {explicit HttpClient(const std::string&) {} HttpResponse Perform(const HttpRequest& r,const std::atomic<bool>&){requests.push_back(r.url);HttpResponse x;auto n=requests.size();assert(n<=pages.size());x.status_code=int(n)==fail_page?500:200;x.body.assign(pages[n-1].begin(),pages[n-1].end());return x;}};
const char* HttpFailureName(const HttpResponse&) {return "fixture";}
}
'''
code += section('constexpr char kUpdateChannelFile[]', 'steam::HttpResponse ReleaseGet(')
code += section('struct ReleaseUpdateJob {', 'void DownloadOrbisDeskRelease(')
code += r'''
static bool downloaded=false;
void DownloadOrbisDeskRelease(steam::HttpClient&,const OrbisDeskReleaseAsset&) {downloaded=true;release_update.busy=false;}
// Finish and destroy the job before create returns to exercise transferred ownership.
int ImmediateWorker(pthread_t*,const pthread_attr_t*,void*(*worker)(void*),void* job) {worker(job);return 0;}
#define pthread_create ImmediateWorker
'''
# The real download function, in the test's folder, for a package that is already there. Any transfer is a failure.
code += r'''
std::string Sha256Hex(const std::string&,bool* ok) {*ok=true;return std::string(64,'a');}
steam::HttpResponse ReleaseGet(steam::HttpClient&,const std::string&,const std::string&,std::size_t) {assert(!"no transfer expected");return {};}
std::optional<std::string> ResolveReleaseAssetUrl(steam::HttpClient&,const OrbisDeskReleaseAsset&,std::string*) {assert(!"no transfer expected");return std::nullopt;}
namespace orbisdesk {struct FreeSpace {bool ok=false;std::uint64_t bytes=0;std::string detail;};FreeSpace MeasureFreeSpace(const char*) {return {};}}
'''
code += section('void DownloadOrbisDeskRelease(', 'void* ReleaseUpdateWorker(').replace(
    'void DownloadOrbisDeskRelease(', 'void RealDownload(').replace('"/data/pkg', '"./pkg')
code += section('void* ReleaseUpdateWorker(', 'bool InOrbisDesk()')
code += section('bool DevUpdateChannel() {', 'bool SaveStartupMode(')
code += r'''
std::string entry(bool dev,const std::string& version,bool draft=false,bool valid=true) {
 std::string tag=std::string(dev?"orbisdesk-dev-":"orbisdesk-")+version+"-0123456789ab";
 return "{\"draft\":"+std::string(draft?"true":"false")+",\"tag_name\":\""+tag+"\",\"assets\":[{\"name\":\"OrbisDesk.pkg\",\"size\":10,\"digest\":\"sha256:"+std::string(valid?64:63,'a')+"\",\"browser_download_url\":\"https://github.com/jl-casella/OrbisDesk/releases/download/"+tag+"/OrbisDesk.pkg\"}]}";
}
std::string page(const std::string& release,int count=1) {std::string body="["+release;for(int i=1;i<count;i++)body+=",{}";return body+"]";}
void reset(bool dev) {files.clear();if(dev)files[kUpdateChannelFile]="channel=dev\n";release_update.busy=false;SetReleaseUpdate([](ReleaseUpdateSnapshot& s){s=ReleaseUpdateSnapshot();});steam::requests.clear();steam::fail_page=0;write_ok=true;downloaded=false;}
int main() {
 std::string error;
 assert(DevReleaseTag("orbisdesk-dev-07.01-0123456789ab"));assert(!DevReleaseTag("orbisdesk-07.01-0123456789ab"));
 std::string mixed="["+entry(false,"07.02")+","+entry(true,"07.04")+","+entry(true,"07.99",true)+","+entry(true,"07.98",false,false)+"]";
 auto dev=ParseOrbisDeskReleases(mixed,true,&error);assert(dev&&dev->version=="07.04");
 auto normal=ParseOrbisDeskReleases(mixed,false,&error);assert(normal&&normal->version=="07.02");
 assert(!ParseOrbisDeskReleases(page(entry(true,"07.04")),false,&error));
 assert(!ParseOrbisDeskReleases(page(entry(false,"07.04")),true,&error));
 // GitHub's prerelease mark decides nothing: main's release is Latest without it, older ones and dev's have it
 for(const char* mark:{"true","false"}) for(bool channel:{false,true}) {
  std::string marked=entry(channel,"07.05");marked.insert(1,"\"prerelease\":"+std::string(mark)+",");
  auto found=ParseOrbisDeskReleases(page(marked),channel,&error);assert(found&&found->version=="07.05");
 }
 assert(!ParseOrbisDeskReleases("not json",true,&error));
 assert(!ParseOrbisDeskReleases(page(entry(true,"07.99",true)),true,&error));
 assert(!ParseOrbisDeskReleases(page(entry(true,"07.99",false,false)),true,&error));
 reset(false);assert(!DevUpdateChannel());assert(SaveUpdateChannel(true)&&DevUpdateChannel()&&ReleaseUpdateStatus().dev);
 files[kUpdateChannelFile]="channel=dev\r\n";assert(DevUpdateChannel());
 for(const auto* bad:{"channel=dev2\n","xchannel=dev\n","channel=dev\nextra=1\n","channel=default\n"}){files[kUpdateChannelFile]=bad;assert(!DevUpdateChannel());}
 assert(SaveUpdateChannel(true));release_update.busy=true;assert(!SaveUpdateChannel(false)&&DevUpdateChannel());release_update.busy=false;
 write_ok=false;assert(!SaveUpdateChannel(false)&&DevUpdateChannel()&&!release_update.busy);write_ok=true;
 assert(SaveUpdateChannel(false)&&!DevUpdateChannel());
 // Until the user chooses, the channel is the installed build's; a saved choice wins over it.
 assert(InstalledVersion()=="07.00");dev_build=1;assert(InstalledVersion()=="07.00 (dev build)");
 reset(false);assert(DevUpdateChannel());files[kUpdateChannelFile]="channel=dev2\n";assert(DevUpdateChannel());
 reset(false);steam::pages={"["+entry(false,"07.05")+","+entry(true,"07.02")+"]"};assert(StartReleaseUpdateJob("",false));
 assert(ReleaseUpdateStatus().dev&&ReleaseUpdateStatus().version=="07.02"&&!files.count(kUpdateChannelFile));
 assert(SaveUpdateChannel(false)&&!DevUpdateChannel());dev_build=0;
 reset(false);assert(!DevUpdateChannel());assert(SaveUpdateChannel(true)&&DevUpdateChannel());
 // Version ordering can differ from commit-date ordering across pages.
 reset(true);steam::pages={page(entry(true,"07.01"),100),page(entry(true,"07.03"))};
 assert(StartReleaseUpdateJob("",false));assert(!release_update.busy&&steam::requests.size()==2);auto state=ReleaseUpdateStatus();assert(state.phase==ReleaseUpdatePhase::kAvailable&&state.version=="07.03"&&state.dev);
 assert(StartReleaseUpdateJob("",true)&&downloaded);assert(!release_update.busy);
 files[kUpdateChannelFile]="channel=default\n";downloaded=false;SetReleaseUpdate([](ReleaseUpdateSnapshot& s){s.phase=ReleaseUpdatePhase::kAvailable;});assert(!StartReleaseUpdateJob("",true)&&!downloaded&&!release_update.busy);
 reset(false);steam::pages={page(entry(false,"06.99"))};assert(StartReleaseUpdateJob("",false));assert(ReleaseUpdateStatus().phase==ReleaseUpdatePhase::kUpToDate);
 reset(true);steam::pages={page(entry(true,"07.01"),100),"[]"};steam::fail_page=2;assert(StartReleaseUpdateJob("",false));assert(ReleaseUpdateStatus().phase==ReleaseUpdatePhase::kFailed&&!release_update.busy);
 reset(true);steam::pages={page(entry(true,"07.01"),100),"not json"};assert(StartReleaseUpdateJob("",false));assert(ReleaseUpdateStatus().phase==ReleaseUpdatePhase::kFailed&&!release_update.busy);
 reset(true);steam::pages=std::vector<std::string>(5,page(entry(false,"07.01"),100));assert(StartReleaseUpdateJob("",false));assert(steam::requests.size()==5&&!release_update.busy);
 // A package already in /data/pkg is reused; the updater is free again and the channel can change.
 {
  reset(true);steam::HttpClient http("");
  OrbisDeskReleaseAsset asset;asset.version="07.01";asset.tag="orbisdesk-dev-07.01-0123456789ab";asset.sha256=std::string(64,'a');asset.size=10;
  assert(mkdir("./pkg",0777)==0);int fd=open("./pkg/OrbisDesk-dev-07.01-0123456789ab.pkg",O_CREAT|O_WRONLY,0666);
  assert(fd>=0&&write(fd,"0123456789",10)==10);close(fd);
  release_update.busy=true;RealDownload(http,asset);
  assert(ReleaseUpdateStatus().phase==ReleaseUpdatePhase::kDownloaded&&!release_update.busy);
  assert(SaveUpdateChannel(false)&&!DevUpdateChannel());
 }
 puts("PASS: actual channel parser, strict saved preference, busy/write failure, pagination, stale download rejection, package reuse and immediate worker ownership under ASan/UBSan");
}
'''
if a.case == 'ownership':
    code = code[:code.index('int main() {')] + r'''
int main() {
 reset(true);steam::pages={page(entry(true,"07.01"))};
 assert(StartReleaseUpdateJob("",false));
 assert(ReleaseUpdateStatus().phase==ReleaseUpdatePhase::kAvailable&&!release_update.busy);
 puts("PASS: immediate worker ownership");
}
'''

with tempfile.TemporaryDirectory(prefix='orbisdesk-update-channel-') as directory:
    work = Path(directory)
    (work / 'test.cpp').write_text(code)
    subprocess.run(['clang++-19', '-std=c++17', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
                    '-Wno-pointer-bool-conversion', '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                    '-no-pie', '-pthread', '-I'+str(a.playden_source / 'src'), str(work / 'test.cpp'),
                    str(a.playden_source / 'src/steam/backend/json.cpp'), '-o', str(work / 'test')], check=True)
    subprocess.run([str(work / 'test')], check=True, timeout=30, cwd=work)
