#!/usr/bin/env python3
"""Issue 278: the Steam client's community controller layout query (native/steam/steam_layouts.inc.cpp).

Builds the QueryFiles request and checks its fields (consumer app 241100, matching file type 15, the app=<id>
key-value tag), parses a QueryFiles reply made here, and checks the log-safe title and the layout file name. The
CM and HTTP calls are stubs: this check makes no network request."""
import pathlib
import subprocess
import tempfile

root = pathlib.Path(__file__).resolve().parents[1]
playden = root / 'upstream/playden-ps5'
code = r'''#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>
#include <cstdarg>
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <vector>
#include "steam/backend/cm_client.h"
#include "steam/backend/http_client.h"
#include "steam/backend/proto_wire.h"
namespace steam = playden::steam;
namespace orbisdesk {
std::string WindowsBasename(const std::string& w){auto i=w.find_last_of("\\/");return i==std::string::npos?w:w.substr(i+1);}
std::string WindowsFolder(const std::string& w){auto i=w.find_last_of("\\/");return i==std::string::npos?"":w.substr(0,i);}
std::string WindowsToUnix(const std::string&){return "";}
bool PathExists(const std::string& p){struct stat st;return stat(p.c_str(),&st)==0;}
}
struct Context{steam::HttpClient* http=nullptr;steam::CmClient* cm=nullptr;};
struct Shell{Context& context;const playden::StoredSession& session;};
void Splash(const std::string&,int=-1){}
void note(const char* f,...){va_list a;va_start(a,f);vprintf(f,a);va_end(a);puts("");}
bool WriteText(const std::string&,const std::string&,mode_t){return false;}
#include "steam/steam_layouts.inc.cpp"
int main(){
  auto q=LayoutQuery(22330);
  steam::proto::Reader r(q);steam::proto::Field f;int n=0;
  while(r.Next(&f)){n++; if(f.number==34){steam::proto::Reader kv;r.Submessage(f,&kv);steam::proto::Field k;kv.Next(&k);if(k.AsString()!="app")return 2;kv.Next(&k);if(k.AsString()!="22330")return 3;}
    if(f.number==5&&f.value!=241100)return 4; if(f.number==12&&f.value!=15)return 5;}
  if(n!=6)return 6;
  steam::proto::Writer d;d.AddFixed64(2,1234567890123ull);d.AddVarint(8,900);d.AddString(10,"https://example/ugc/1");d.AddString(16,"KB \"layout\"\x01");
  steam::proto::Writer resp;resp.AddVarint(1,42);resp.AddMessage(2,d);resp.AddMessage(2,d);
  std::uint32_t total=0;auto files=LayoutResults(resp.bytes(),&total);
  if(total!=42||files.size()!=2||files[0].id!=1234567890123ull||files[0].size!=900||files[0].url!="https://example/ugc/1")return 7;
  if(LogSafe(files[0].title)!="KB ?layout??")return 8;
  if(LayoutName("C:\\Games\\Oblivion\\Oblivion.EXE")!="oblivion.exe")return 9;
  puts("ok");return 0;}
namespace playden::steam {
const char* CmErrorName(CmError){return "stub";}
const char* HttpErrorName(HttpError){return "stub";}
HttpResponse HttpClient::Perform(const HttpRequest&,const std::atomic<bool>&){return {};}
CmError CmClient::WithServiceSession(const StoredSession&,std::uint32_t,const std::atomic<bool>&,
  const std::function<CmError(const ServiceCall&,std::uint64_t)>&){return CmError::kNone;}
}
'''
with tempfile.TemporaryDirectory() as work:
    source = pathlib.Path(work) / 'check.cpp'
    binary = pathlib.Path(work) / 'check'
    source.write_text(code)
    subprocess.run(['g++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-Wno-misleading-indentation',
                    '-Wno-unused-parameter', '-fsanitize=address,undefined', '-fno-sanitize=vptr',
                    f'-I{root / "native"}', f'-I{root / "native/steam"}', f'-I{playden / "src"}',
                    f'-I{playden / "include"}', str(source), str(playden / 'src/steam/backend/proto_wire.cpp'),
                    '-o', str(binary)], check=True)
    result = subprocess.run([str(binary)], capture_output=True, text=True)
    assert result.returncode == 0 and result.stdout.strip() == 'ok', (result.returncode, result.stdout, result.stderr)
print('steam layouts host test passed')
