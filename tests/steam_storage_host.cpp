// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the production storage, install-record and shortcut implementations.
#include "steam_storage.h"
#include "steam_shortcut.h"
#include "steam_known_games.h"
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <exception>
#include <pthread.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
namespace fs=std::filesystem;
using namespace orbisdesk;
static void note(const char*,...) {}
static void put(const std::string& p,const std::string& b){fs::create_directories(fs::path(p).parent_path());std::ofstream f(p,std::ios::binary);f<<b;assert(f.good());}
static std::string get(const std::string& p){std::ifstream f(p,std::ios::binary);return {std::istreambuf_iterator<char>(f),{}};}
static std::string home,in,usb0,usb1,state;
static unsigned cases;
static void setup(){
  StorageTestHook({});fs::remove_all(home);fs::create_directories(home);fs::current_path(home);
  in=home+"/internal";state=home+"/state";usb0=home+"/usb0";usb1=home+"/usb1";
  for(auto p:{in,usb0,usb1,home+"/wine-prefix/drive_c"})fs::create_directories(p);
  StorageTestPaths(in,state,{usb0,usb1});
}
static GameStorage volume(unsigned n){auto s=GameStorages().at(n);std::string e;assert(PrepareGameStorage(&s,&e));return s;}
static std::string fixture(unsigned app=70){
  auto root=in+"/"+std::to_string(app);
  put(root+"/game.exe",std::string(1100000,'A'));put(root+"/empty","");
  put(root+"/sub/settings.ini","saved preferences");put(root+"/sub/.orbisdesk-move-token","ordinary nested file");
  put(root+"/steam_settings/configs.user.ini","emulator settings");fs::create_directories(root+"/empty-directory");
  put(root+"/.orbisdesk-install.json","{\"format\":2,\"app\":"+std::to_string(app)+",\"name\":\"Test Game\",\"installdir\":\"Test Game\",\"language\":\"spanish\",\"branch\":\"public\",\"installed_at\":1234,\"bytes\":1100000,\"depots\":[{\"id\":7001,\"manifest\":\"99001\",\"owner\":"+std::to_string(app)+"},{\"id\":7002,\"manifest\":\"99002\",\"owner\":77}],\"launches\":[{\"executable\":\"game.exe\",\"arguments\":\"-test 42\",\"working_dir\":\"sub\",\"present\":true,\"pe\":true,\"arch\":\"x86\"}]}");
  assert(RememberGameStorage(app,volume(0),true));return root;
}
static bool links(unsigned app,const std::string& source,const std::string& dest){
  // No source deletion is permitted before the shortcut transaction.
  assert(fs::exists(source+"/game.exe"));assert(get(dest+"/game.exe")==get(source+"/game.exe"));
  InstalledRecord r;assert(ReadInstallRecord(dest,&r));assert(r.app==app&&r.format==2&&r.launches.size()==1&&r.checks.at(0).pe);
  InstallResult result;result.ok=true;result.launches=r.launches;result.checks=r.checks;
  auto s=WriteGameShortcuts(app,"Test Game",result,dest,r.language,source);return s.prefix&&!s.failed;
}
static MoveResult move(const std::string& source,GameStorage target,std::atomic<bool>& cancel,MoveProgress& p){
  // Console workers must not depend on the host's multi-megabyte default stack.
  struct Work {const std::string& source;GameStorage target;std::atomic<bool>& cancel;MoveProgress& progress;MoveResult result;std::exception_ptr error;};
  Work work{source,target,cancel,p,{},nullptr};pthread_attr_t attr;assert(!pthread_attr_init(&attr));assert(!pthread_attr_setstacksize(&attr,128*1024));
  pthread_t thread;assert(!pthread_create(&thread,&attr,[](void* value)->void*{auto& w=*static_cast<Work*>(value);
    try{w.result=MoveInstalledGame(70,w.source,w.target,w.cancel,true,&w.progress,[&](const std::string& dest){return links(70,w.source,dest);},note);}catch(...){w.error=std::current_exception();}return nullptr;},&work));
  pthread_attr_destroy(&attr);assert(!pthread_join(thread,nullptr));if(work.error)std::rethrow_exception(work.error);return work.result;
}
static void pass(const char* name){++cases;std::cout<<"PASS "<<name<<std::endl;}
static std::vector<std::string> g_notes;
static void keep_note(const char* fmt,...){char line[512];va_list ap;va_start(ap,fmt);vsnprintf(line,sizeof line,fmt,ap);va_end(ap);g_notes.push_back(line);}
int main(int argc,char**argv){
  assert(argc==2);home=argv[1];
  setup();auto src=fixture();auto target=volume(2);std::atomic<bool> cancel{false};MoveProgress p;
  auto r=move(src,target,cancel,p);assert(r.ok&&!r.cleanup_pending&&!fs::exists(src));auto dest=StorageGameRoot(target,70);
  assert(FindGameRoot(70)==dest&&KnownInstalledGame(70)&&GameLocationAvailable(70)&&!PendingGameMove(70));
  assert(p.total==p.copied&&p.total==p.verified&&p.files==p.files_done&&p.total>1100000);
  assert(get(dest+"/sub/.orbisdesk-move-token")=="ordinary nested file"&&fs::is_directory(dest+"/empty-directory"));
  auto link=home+"/wine-prefix/drive_c/users/orbis/Desktop/Test Game.lnk";
  assert(get(link).find("E:\\Steam Games\\70\\game.exe")!=std::string::npos);
  MoveProgress back;r=move(dest,volume(0),cancel,back);assert(r.ok&&!r.cleanup_pending&&FindGameRoot(70)==src&&!fs::exists(dest));
  assert(get(link).find("Z:\\orbisdesk\\steam-games\\70\\game.exe")!=std::string::npos);pass("round trip, exact internal root, bytes, metadata, shortcuts and progress");

  setup();src=fixture();
  InstalledRecord install_record;assert(ReadInstallRecord(src,&install_record));
  assert(install_record.name=="Test Game"&&install_record.install_dir=="Test Game"&&install_record.branch=="public");
  assert(install_record.depots.size()==2&&install_record.depots[0].manifest==99001&&install_record.depots[0].owner_app==70&&
         install_record.depots[1].id==7002&&install_record.depots[1].owner_app==77);
  const auto client=home+"/steam-client/client";
  put(client+"/steamapps/libraryfolders.vdf",R"VDF("libraryfolders"
{
	"0"
	{
		"path"		"Z:\\orbisdesk\\steam-client\\client"
		"label"		"Keep this library"
		"contentid"		"0"
		"totalsize"		"0"
		"apps"
		{
		}
	}
}
)VDF");
  std::string registration_error;
  assert(RegisterValveSteamGame(src,client,"Z:\\orbisdesk\\steam-client\\client",&registration_error,nullptr)&&registration_error.empty());
  const auto alias=in+"/steamapps/common/Test Game";
  assert(fs::is_symlink(alias)&&fs::read_symlink(alias)==src);
  const auto manifest=get(in+"/steamapps/appmanifest_70.acf");
  assert(manifest.find("\"appid\"\t\t\"70\"")!=std::string::npos);
  assert(manifest.find("\"7001\"")!=std::string::npos&&manifest.find("\"manifest\"\t\t\"99001\"")!=std::string::npos);
  assert(manifest.find("\"dlcappid\"\t\t\"77\"")!=std::string::npos);
  assert(RegisterValveSteamGame(src,client,"Z:\\orbisdesk\\steam-client\\client",&registration_error,nullptr));
  const auto libraries=get(client+"/steamapps/libraryfolders.vdf");
  assert(libraries.find("Keep this library")!=std::string::npos);
  assert(libraries.find("Z:\\\\orbisdesk\\\\steam-client\\\\client")!=std::string::npos);
  assert(libraries.find("Z:\\\\orbisdesk\\\\steam-games")!=std::string::npos);
  assert(libraries.find("\"70\"")!=std::string::npos);
  assert(UnregisterValveSteamGame(install_record,src,client));
  assert(!fs::exists(alias)&&!fs::exists(in+"/steamapps/appmanifest_70.acf"));
  pass("Valve client registration: existing install is linked, DLC depots recorded, repeat safe, library list preserved");

  setup();src=fixture();target=volume(2);MoveProgress partial;
  StorageTestHook([&](const char* stage,const std::string&){if(std::string(stage)=="copied_chunk")cancel=true;});
  r=move(src,target,cancel,partial);assert(!r.ok&&r.canceled&&fs::exists(src+"/game.exe")&&PendingGameMove(70));
  StorageTestHook({});cancel=false;MoveProgress resume;r=move(src,target,cancel,resume);assert(r.ok&&!PendingGameMove(70));pass("cancel preserves source and resumes owned partial copy");

  setup();src=fixture();target=volume(2);MoveProgress unplug;bool once=false;
  StorageTestHook([&](const char* stage,const std::string&){if(!once&&std::string(stage)=="copied_chunk"){once=true;fs::rename(usb1,usb1+"-unplugged");}});
  r=move(src,target,cancel,unplug);assert(!r.ok&&fs::exists(src+"/game.exe")&&!fs::exists(usb1));
  StorageTestHook({});fs::rename(usb1+"-unplugged",usb1);MoveProgress replug;r=move(src,target,cancel,replug);assert(r.ok);pass("USB unplug does not recreate mount; reconnect resumes");
  fs::rename(usb1,usb1+"-unplugged");assert(KnownInstalledGame(70)&&!GameLocationAvailable(70)&&FindGameRoot(70)==StorageGameRoot(target,70));
  fs::create_directories(usb1);auto replacement=volume(2);assert(replacement.id!=target.id);put(StorageGameRoot(replacement,70)+"/.orbisdesk-install.json","{\"app\":70}");
  assert(!GameLocationAvailable(70));std::string error;assert(!PrepareGameStorage(&target,&error));pass("offline installs retained and wrong USB identity rejected");

  setup();src=fixture();target=volume(2);MoveProgress corrupt;
  StorageTestHook([](const char* stage,const std::string& path){if(std::string(stage)=="verify"){std::fstream f(path+"/game.exe",std::ios::binary|std::ios::in|std::ios::out);f.put('B');}});
  r=move(src,target,cancel,corrupt);assert(!r.ok&&fs::exists(src+"/game.exe"));StorageTestHook({});MoveProgress retry;r=move(src,target,cancel,retry);assert(r.ok);pass("byte verification detects corruption before source deletion");

  for(const auto* crash:{"destination_published","location_saved"}){
    setup();src=fixture();target=volume(2);MoveProgress crashp;
    StorageTestHook([&](const char* stage,const std::string&){if(std::string(stage)==crash)throw std::runtime_error("simulated process interruption");});
    bool caught=false;try{move(src,target,cancel,crashp);}catch(const std::runtime_error&){caught=true;}assert(caught&&fs::exists(src+"/game.exe"));StorageTestHook({});
    MoveProgress recovered;
    if(std::string(crash)=="location_saved"){assert(FinishGameMove(70,&recovered,&error,note));assert(!fs::exists(src));}
    else {r=move(src,target,cancel,recovered);assert(r.ok&&!r.cleanup_pending);}
    assert(!PendingGameMove(70));pass(crash);
  }

  setup();src=fixture();target=volume(2);put(StorageGameRoot(target,70)+"/user-file","do not touch");MoveProgress occupied;r=move(src,target,cancel,occupied);assert(!r.ok&&get(StorageGameRoot(target,70)+"/user-file")=="do not touch"&&fs::exists(src+"/game.exe"));pass("existing destination never overwritten");
  for(bool fifo:{false,true}){
    setup();src=fixture();target=volume(2);put(home+"/outside","outside");
    if(fifo)assert(!mkfifo((src+"/special").c_str(),0600));else fs::create_symlink(home+"/outside",src+"/special");
    MoveProgress special;r=move(src,target,cancel,special);assert(!r.ok&&get(home+"/outside")=="outside"&&fs::exists(src+"/game.exe"));pass(fifo?"FIFO rejected without blocking":"symlink rejected without following");
  }
  setup();src=fixture();target=volume(2);int fd=open((src+"/large").c_str(),O_WRONLY|O_CREAT,0644);assert(fd>=0&&!ftruncate(fd,5ull<<30));close(fd);
  StorageTestHook([&](const char* stage,const std::string&){if(std::string(stage)=="scanned")cancel=true;});MoveProgress large;r=move(src,target,cancel,large);assert(!r.ok&&large.total>(5ull<<30)&&fs::exists(src+"/large"));cancel=false;pass("64-bit sizes above 4 GiB");
  setup();src=fixture();target=volume(2);auto free=MeasureFreeSpace(target.mount);assert(free.ok&&free.total_bytes>=free.bytes);
  fd=open((src+"/too-large").c_str(),O_WRONLY|O_CREAT,0644);assert(fd>=0&&!ftruncate(fd,free.bytes+1));close(fd);MoveProgress full;r=move(src,target,cancel,full);assert(!r.ok&&r.failure.find("NOT ENOUGH")!=std::string::npos&&fs::exists(src+"/game.exe"));pass("insufficient space stops before copying");
  setup();src=fixture();target=volume(2);put(home+"/wine-prefix/drive_c/users/orbis/Desktop/Test Game.lnk","custom shortcut");MoveProgress custom;r=move(src,target,cancel,custom);assert(r.ok&&get(home+"/wine-prefix/drive_c/users/orbis/Desktop/Test Game.lnk")=="custom shortcut");pass("custom shortcut preserved");
  {
    // Counter-Strike's appinfo shape: Half-Life's engine/content as depotfromapp 70 with sharedinstall "2" (no
    // manifest of its own), a sharedinstall "1" redistributable, a low-violence depot and its own content
    using playden::steam::AppInfo;using playden::steam::DepotInfo;
    auto depot=[](std::uint32_t id,std::optional<std::uint32_t> from,bool shared,std::uint64_t gid,const char* lang,bool lv){
      DepotInfo d;d.id=id;d.depot_from_app=from;d.shared_install=shared;if(gid)d.manifest_gid=gid;d.language=lang;d.low_violence=lv;return d;};
    AppInfo cs;cs.app_id=10;
    cs.depots={depot(1,70,false,0,"",false),depot(6,70,false,0,"",true),depot(75,70,false,0,"spanish",false),
               depot(228988,228980,true,0,"",false),depot(11,std::nullopt,false,111,"",false),depot(5,70,false,0,"",false)};
    AppInfo hl;hl.app_id=70;hl.depots={depot(1,std::nullopt,false,1001,"",false),depot(6,std::nullopt,false,1006,"",true),
                                       depot(75,std::nullopt,false,1075,"spanish",false)};
    AppInfo redist;redist.app_id=228980;redist.depots={depot(228988,std::nullopt,false,2288,"english",false)};
    auto sources=SharedDepotSources(cs);assert((sources==std::vector<std::uint32_t>{70,228980}));
    auto adopted=AdoptSharedDepots(&cs,{{70,hl},{228980,redist}},note);
    assert((adopted==std::set<std::uint32_t>{1,75,228988}));
    auto find=[&](std::uint32_t id)->const DepotInfo&{for(auto& d:cs.depots)if(d.id==id)return d;throw std::runtime_error("depot");};
    assert(find(1).manifest_gid==1001u&&!find(1).shared_install&&find(75).language=="spanish"&&find(75).manifest_gid==1075u);
    assert(find(228988).manifest_gid==2288u&&find(228988).language.empty()&&!find(228988).shared_install);
    assert(!find(6).manifest_gid&&!find(5).manifest_gid&&find(11).manifest_gid==111u);
    pass("depotfromapp engine depots adopted with their language, low violence and unlisted left out");
  }
  {
    // a game's folder that is already gone counts as removed; one with files in folders goes whole
    const auto root=home+"/uninstall-gone";
    const auto gone=RemoveGameFolder(root,keep_note,nullptr);assert(gone.ok&&!gone.failures&&!gone.first_errno);
    fs::create_directories(root+"/bin/sub");std::ofstream(root+"/bin/sub/a.dll")<<"x";std::ofstream(root+"/game.exe")<<"x";
    const auto removed=RemoveGameFolder(root,keep_note,nullptr);
    assert(removed.ok&&removed.files==2&&removed.folders==2&&!fs::exists(root));
    pass("uninstall: a folder that is already gone counts as removed");
  }
  {
    // Dreamfall Chapters' shape (#626): Windows 32/64-bit content depots, Mac/Linux ones, a DLC depot without an OS.
    // The family license's package lists only the DLC depot: the game's own Windows depots are tried anyway (the
    // depot key request decides), and a license list that covers them keeps its own choice without the fallback.
    using playden::steam::AppInfo;using playden::steam::DepotInfo;using playden::steam::AppLaunch;
    auto depot=[](std::uint32_t id,const char* os,const char* arch,std::optional<std::uint32_t> dlc){
      DepotInfo d;d.id=id;d.os_list=os;d.os_arch=arch;d.dlc_app_id=dlc;d.manifest_gid=id*10ull;d.size=1000;return d;};
    AppInfo app;app.app_id=237850;app.name="Dreamfall Chapters";app.install_dir="Dreamfall Chapters";
    app.depots={depot(237851,"windows","32",std::nullopt),depot(237852,"macos","64",std::nullopt),
                depot(237854,"windows","64",std::nullopt),depot(320530,"","",320530)};
    app.dlc_app_ids={320530};
    AppLaunch launch;launch.id="0";launch.executable="Dreamfall Chapters.exe";launch.os_list="windows";launch.type="default";
    app.launches={launch};
    playden::steam::AcquisitionResult licenses;licenses.error=playden::steam::CmError::kNone;
    licenses.owned_apps={237850,320530};licenses.owned_depots={320530};
    auto& notes=g_notes;notes.clear();
    const NoteFn keep=keep_note;
    InstallPlan plan;
    assert(PlanInstall(app,{},licenses,"english",keep,&plan));
    bool fallback=false,has64=false;
    for(auto& n:notes)if(n.find("licence_fallback app=237850 depots=237851,237854")!=std::string::npos)fallback=true;
    for(auto& d:plan.depots)if(d.id==237854)has64=true;
    assert(fallback&&has64&&plan.failure.empty());
    // the license list covers the Windows depots: no fallback
    notes.clear();licenses.owned_depots={237851,237854,320530};InstallPlan covered;
    assert(PlanInstall(app,{},licenses,"english",keep,&covered));
    for(auto& n:notes)assert(n.find("licence_fallback")==std::string::npos);
    pass("family license without the game's Windows depots: they are tried, the key request decides (#626)");
  }
  {
    // a SteamStub game: its shortcut is the launcher's (steam-open.exe --play <app>) with the game's icon, an
    // uninstall knows it as this game's, and a same-named link of another game's --play stays
    setup();auto root=fixture(71);InstalledRecord r;assert(ReadInstallRecord(root,&r));
    InstallResult result;result.ok=true;result.launches=r.launches;result.checks=r.checks;result.checks.at(0).steamstub=true;
    auto s=WriteGameShortcuts(71,"Stub Game",result,root,r.language);
    assert(s.prefix&&s.launcher&&!s.desktop.empty()&&!s.start.empty()&&s.skipped.empty());
    const auto desktop=home+"/wine-prefix/drive_c/users/orbis/Desktop/Stub Game.lnk";
    const auto bytes=get(desktop);
    assert(bytes.find(std::string(kLauncherImage)+'\0')!=std::string::npos);
    auto utf16=[](const std::string& a){std::string o;for(char c:a){o+=c;o+='\0';}return o;};
    assert(bytes.find(utf16("--play 71"))!=std::string::npos&&bytes.find(utf16("game.exe"))!=std::string::npos);
    auto removed=RemoveGameShortcuts(71,"Stub Game");assert(removed.desktop=="removed"&&removed.start=="removed");
    put(desktop,ShortcutBytes(kLauncherImage,"Stub Game",LauncherArguments(72),kLauncherFolder));
    removed=RemoveGameShortcuts(71,"Stub Game");assert(removed.desktop=="not_ours"&&fs::exists(desktop));
    // a move to another drive (previous_root) rewrites this game's own link only: --play 71 is not --play 719
    const auto before=StorageGameRoot(volume(2),71);
    const auto theirs=ShortcutBytes(kLauncherImage,"Stub Game",LauncherArguments(719),kLauncherFolder);
    put(desktop,theirs);WriteGameShortcuts(71,"Stub Game",result,root,r.language,before);assert(get(desktop)==theirs);
    put(desktop,ShortcutBytes(kLauncherImage,"Stub Game",LauncherArguments(71),kLauncherFolder));
    assert(!WriteGameShortcuts(71,"Stub Game",result,root,r.language,before).desktop.empty()&&get(desktop)==bytes);
    pass("SteamStub game shortcut through the launcher, moved and removed as its own");
  }
  {
    // an Epic or GOG game's shortcuts (steam-open.exe --store <app>): removed as its own whatever its icon path's
    // length. A 51-character icon path's count reads as "3" after the arguments, which once made Tyrian 2000's
    // "not_ours". Another game's --store, longer or shorter, stays.
    setup();
    const std::string icon51="Z:\\orbisdesk\\gog-games\\1207658901\\DOSBOX\\DOSBox.exe";
    assert(icon51.size()==51);
    auto s=WriteStoreShortcuts(762064078,"Tyrian 2000","GOG",icon51);
    assert(s.prefix&&!s.desktop.empty()&&!s.start.empty());
    auto removed=RemoveStoreShortcuts(762064078,"Tyrian 2000","GOG");
    assert(removed.desktop=="removed"&&removed.start=="removed");
    const auto desktop=home+"/wine-prefix/drive_c/users/orbis/Desktop/Store Game.lnk";
    put(desktop,ShortcutBytes(kLauncherImage,"Store Game",StoreArguments(123),kLauncherFolder,icon51));
    assert(RemoveStoreShortcuts(12,"Store Game","GOG").desktop=="not_ours"&&fs::exists(desktop));
    put(desktop,ShortcutBytes(kLauncherImage,"Store Game",StoreArguments(12),kLauncherFolder,icon51));
    assert(RemoveStoreShortcuts(123,"Store Game","GOG").desktop=="not_ours"&&fs::exists(desktop));
    assert(RemoveStoreShortcuts(12,"Store Game","GOG").desktop=="removed"&&!fs::exists(desktop));
    // the same for a Steam game's launcher link: --play 7 is not --play 71
    const auto play=home+"/wine-prefix/drive_c/users/orbis/Desktop/Play Game.lnk";
    put(play,ShortcutBytes(kLauncherImage,"Play Game",LauncherArguments(71),kLauncherFolder));
    assert(RemoveGameShortcuts(7,"Play Game").desktop=="not_ours"&&fs::exists(play));
    assert(RemoveGameShortcuts(71,"Play Game").desktop=="removed");
    pass("store shortcuts removed as their own whatever the icon path; another game's --store or --play stays");
  }
  {
    // a game without SteamStub whose launch mode is ColdClient: the launcher's shortcut too; back to Direct, the exe's
    setup();auto root=fixture(73);InstalledRecord r;assert(ReadInstallRecord(root,&r));
    InstallResult result;result.ok=true;result.launches=r.launches;result.checks=r.checks;
    auto s=WriteGameShortcuts(73,"Cold Game",result,root,r.language,"",true);
    assert(s.prefix&&s.launcher&&!s.desktop.empty());
    const auto desktop=home+"/wine-prefix/drive_c/users/orbis/Desktop/Cold Game.lnk";
    assert(get(desktop).find(std::string(kLauncherImage)+'\0')!=std::string::npos);
    s=WriteGameShortcuts(73,"Cold Game",result,root,r.language);
    assert(s.prefix&&!s.launcher&&!s.desktop.empty()&&get(desktop).find(std::string(kLauncherImage)+'\0')==std::string::npos);
    pass("ColdClient launch mode shortcut through the launcher, Direct back to the exe");
  }
  {
    // the executable chosen on a Steam game's page (2026-11-29, GTA IV: GTAIV.exe instead of Steam's launcher)
    setup();auto root=fixture(74);InstalledRecord r;assert(ReadInstallRecord(root,&r));
    put(root+"/GTAIV/GTAIV.exe",std::string(4096,'B'));
    assert(!ReadLaunchOverride(root).set);
    auto steams=ChooseLaunchEntry(r.launches,r.checks,root,r.language);
    assert(steams.ok&&!steams.chosen&&steams.image.find("game.exe")!=std::string::npos);
    LaunchOverride chosen;chosen.set=true;chosen.program="GTAIV\\GTAIV.exe";chosen.arguments="-norestrictions -windowed";
    assert(WriteLaunchOverride(root,chosen));
    auto back=ReadLaunchOverride(root);
    assert(back.set&&back.program=="GTAIV/GTAIV.exe"&&back.folder.empty()&&back.arguments=="-norestrictions -windowed");
    auto entry=ChooseLaunchEntry(r.launches,r.checks,root,r.language);
    assert(entry.ok&&entry.chosen&&!entry.chosen_missing&&entry.index==r.checks.size());
    assert(entry.image==StorageWindowsPath(root,"GTAIV/GTAIV.exe")&&entry.directory==StorageWindowsPath(root,"GTAIV"));
    assert(entry.arguments=="-norestrictions -windowed");  // Steam's "-test 42" left out; not a Source game: no -language
    // the shortcut starts it
    InstallResult result;result.ok=true;result.launches=r.launches;result.checks=r.checks;
    auto s=WriteGameShortcuts(74,"Chosen Game",result,root,r.language);
    assert(s.prefix&&!s.launcher&&!s.desktop.empty());
    const auto desktop=get(home+"/wine-prefix/drive_c/users/orbis/Desktop/Chosen Game.lnk");
    assert(desktop.find(StorageWindowsPath(root,"GTAIV/GTAIV.exe")+'\0')!=std::string::npos);
    // a SteamStub record doesn't block it (the chosen exe is not one of Steam's), "." starts it in the game's folder
    auto stub=r.checks;stub.at(0).steamstub=true;
    chosen.folder=".";assert(WriteLaunchOverride(root,chosen));
    entry=ChooseLaunchEntry(r.launches,stub,root,r.language);
    assert(entry.ok&&entry.chosen&&entry.directory==StorageWindowsPath(root,""));
    // Steam's own exe chosen: its SteamStub check still applies
    chosen.program="game.exe";chosen.folder.clear();assert(WriteLaunchOverride(root,chosen));
    entry=ChooseLaunchEntry(r.launches,stub,root,r.language);
    assert(!entry.ok&&entry.chosen&&entry.skipped=="steamstub");
    entry=ChooseLaunchEntry(r.launches,stub,root,r.language,true);
    assert(entry.ok&&entry.chosen&&entry.index==0);
    // gone: Steam's entry meanwhile, and the page is told
    chosen.program="GTAIV/gone.exe";assert(WriteLaunchOverride(root,chosen));
    entry=ChooseLaunchEntry(r.launches,r.checks,root,r.language);
    assert(entry.ok&&!entry.chosen&&entry.chosen_missing&&entry.image==steams.image);
    // never outside the game's folder
    chosen.program="../other/x.exe";assert(!WriteLaunchOverride(root,chosen));
    put(root+"/"+kLaunchOverrideFile,"program=../../x.exe\n");assert(!ReadLaunchOverride(root).set);
    // Steam's entry again
    assert(WriteLaunchOverride(root,LaunchOverride{})&&!fs::exists(root+"/"+kLaunchOverrideFile));
    assert(WriteLaunchOverride(root,LaunchOverride{}));
    entry=ChooseLaunchEntry(r.launches,r.checks,root,r.language);
    assert(entry.ok&&!entry.chosen&&!entry.chosen_missing&&entry.image==steams.image);
    pass("chosen executable: Play, shortcut and plan start it; SteamStub, gone, escape and Steam's entry again");
  }
  {
    // a game listed with known arguments (steam_known_games.h: Black Mesa's -oldgameui, 06.64 run 0437)
    setup();auto root=fixture(362890);InstalledRecord r;assert(ReadInstallRecord(root,&r));
    auto entry=ChooseLaunchEntry(r.launches,r.checks,root,r.language);
    assert(entry.ok&&!entry.chosen&&entry.arguments=="-test 42 -oldgameui");
    auto has=r.launches;has.at(0).arguments="-oldgameui -steam";  // Steam's entry has it already: not twice
    entry=ChooseLaunchEntry(has,r.checks,root,r.language);
    assert(entry.ok&&entry.arguments=="-oldgameui -steam");
    LaunchOverride chosen;chosen.set=true;chosen.program="game.exe";chosen.arguments="-steam";  // the user's choice wins
    assert(WriteLaunchOverride(root,chosen));
    entry=ChooseLaunchEntry(r.launches,r.checks,root,r.language);
    assert(entry.ok&&entry.chosen&&entry.arguments=="-steam");
    auto other=fixture(75);InstalledRecord o;assert(ReadInstallRecord(other,&o));  // a game not listed: Steam's alone
    entry=ChooseLaunchEntry(o.launches,o.checks,other,o.language);
    assert(entry.ok&&entry.arguments=="-test 42");
    pass("known arguments: added to Steam's entry once, not to a chosen executable or an unlisted game");
  }
  {
    // the 04.79 library test's games (steam_known_games.h): a two-word argument is added and found as one
    setup();auto root=fixture(257510);InstalledRecord r;assert(ReadInstallRecord(root,&r));
    auto entry=ChooseLaunchEntry(r.launches,r.checks,root,r.language);
    assert(entry.ok&&entry.arguments=="-test 42 +gfx_strAPI Direct3D11");
    auto has=r.launches;has.at(0).arguments="+gfx_strAPI Direct3D11";
    entry=ChooseLaunchEntry(has,r.checks,root,r.language);
    assert(entry.ok&&entry.arguments=="+gfx_strAPI Direct3D11");
    assert(std::string(KnownLaunchModeName(320))=="online"&&std::string(KnownLaunchModeName(6300))=="online"&&
           std::string(KnownLaunchModeName(6310))=="online"&&!KnownLaunchModeName(257510));
    assert(std::string(KnownExecutableProgram(320))=="hl2mp_win64.exe"&&!KnownExecutableProgram(6310));
    assert(!KnownExecutableFor(320)->folder);  // the program's own folder
    const KnownExecutable* gladius=KnownExecutableFor(489630);  // a program in a subfolder, started in the game's
    assert(gladius&&std::string(gladius->folder)=="."&&std::string(KnownLaunchModeName(489630))=="online");
    LaunchOverride known;known.set=true;known.program=gladius->program;known.folder=gladius->folder;
    assert(WriteLaunchOverride(root,known));
    const LaunchOverride back=ReadLaunchOverride(root);
    assert(back.set&&back.program=="Binaries/Windows-x86_64/Gladius.exe"&&back.folder==".");
    assert(WriteLaunchOverride(root,LaunchOverride{}));
    pass("known games: Talos's renderer argument, HL2DM's and Gladius's executables, Online for five games");
  }
  {
    // installscript.vdf's Registry as a seed: Skyrim SE's own script (HKLM to the 32-bit view, %INSTALLDIR%)
    const std::string skyrim=
      "\"InstallScript\"\n{\n\t\"Registry\"\n\t{\n\t\t\"HKEY_LOCAL_MACHINE\\\\SOFTWARE\\\\Bethesda Softworks\\\\Skyrim Special Edition\\\\\"\n"
      "\t\t{\n\t\t\t\"string\"\n\t\t\t{\n\t\t\t\t\"Installed Path\"\t\t\"%INSTALLDIR%\\\\\"\n\t\t\t}\n\t\t}\n\t}\n"
      "\t\"Copy Folders\"\n\t{\n\t\t\"Skyrim Special Edition\"\n\t\t{\n\t\t\t\"SrcFolder 1\"\t\t\"%INSTALLDIR%\\\\Skyrim\"\n"
      "\t\t\t\"DstFolder 1\"\t\t\"%USER_MYDOCS%\\\\My Games\\\\Skyrim Special Edition\"\n\t\t}\n\t}\n}\n"
      "\"kvsignatures\"\n{\n\t\"InstallScript\"\t\t\"a59e\"\n}\n";
    unsigned values=0;
    const std::string seed=InstallScriptRegistrySeed(skyrim,"Z:\\orbisdesk\\steam-games\\489830",&values);
    assert(values==1);
    assert(seed.find("\n[HKLM32\\SOFTWARE\\Bethesda Softworks\\Skyrim Special Edition]\n"
                     "\"Installed Path\"=string:\"Z:\\\\orbisdesk\\\\steam-games\\\\489830\\\\\"\n")!=std::string::npos);
    // HKCU, a dword, a value with another token left out, a hive Steam does not write, comments
    const std::string mixed=
      "// a comment\n\"InstallScript\" { \"Registry\" { \"HKEY_CURRENT_USER\\\\Software\\\\Example\" {"
      " \"dword\" { \"Number\" \"0x2a\" \"Bad\" \"x1\" } \"string\" { \"Docs\" \"%USER_MYDOCS%\\\\x\" \"Q\" \"say \\\"hi\\\"\" } }"
      " \"HKEY_CLASSES_ROOT\\\\x\" { \"string\" { \"a\" \"b\" } } } }";
    const std::string second=InstallScriptRegistrySeed(mixed,"D:\\g",&values);
    assert(values==2&&second.find("[HKCU\\Software\\Example]\n\"Number\"=dword:42\n\"Q\"=string:\"say \\\"hi\\\"\"\n")!=std::string::npos);
    assert(second.find("Docs")==std::string::npos&&second.find("Bad")==std::string::npos&&second.find("x]")==std::string::npos);
    // nothing to write, malformed
    assert(InstallScriptRegistrySeed("\"InstallScript\" { }",".",&values).empty()&&!values);
    assert(InstallScriptRegistrySeed("\"InstallScript\" { \"Registry\" { ",".",&values).empty()&&!values);
    pass("installscript.vdf Registry as a registry seed");
  }
  {
    // a known game's settings file (Skyrim SE): the game's default, its preset, the listed lines; only when missing
    assert(MergeIni("[A]\r\nx=1\r\n; c\r\n[B]\r\ny=2\r\n","[b]\nY=3\nz=4\n[C]\nw=5\n")==
           "[A]\r\nx=1\r\n; c\r\n[B]\r\nY=3\r\nz=4\r\n[C]\r\nw=5\r\n");
    const std::string work=home+"/known",root=work+"/489830";
    fs::create_directories(work);const auto cwd=fs::current_path();fs::current_path(work);
    put(root+"/Skyrim/SkyrimPrefs.ini","[Display]\r\nbFull Screen=0\r\niSize W=1920\r\nfShadowDistance=8000.0000\r\n[Controls]\r\nfMouse=1\r\n");
    put(root+"/LOW.INI","[Display]\nfShadowDistance=3000\n");
    const std::string target=work+"/wine-prefix/drive_c/users/orbis/Documents/My Games/Skyrim Special Edition/SkyrimPrefs.ini";
    assert(!WriteKnownSettings(root,70,note)&&!fs::exists(target));  // not a listed game
    assert(WriteKnownSettings(root,489830,note));
    const std::string prefs=get(target);
    assert(prefs.find("bFull Screen=1\r\n")!=std::string::npos&&prefs.find("bFull Screen=0")==std::string::npos);
    assert(prefs.find("iSize W=1280\r\n")!=std::string::npos&&prefs.find("iSize H=720\r\n")!=std::string::npos);
    assert(prefs.find("fShadowDistance=3000\r\n")!=std::string::npos&&prefs.find("[Controls]\r\nfMouse=1\r\n")!=std::string::npos);
    put(target,"mine");assert(!WriteKnownSettings(root,489830,note)&&get(target)=="mine");  // never over the user's file
    fs::remove(target);fs::remove(root+"/LOW.INI");assert(!WriteKnownSettings(root,489830,note)&&!fs::exists(target));
    fs::current_path(cwd);
    pass("known settings file: default, preset and lines merged, only when missing");
  }
  {  // #630: the overlay settings beside a known game's EXE, found in any letter case, never over one there
    const std::string root=home+"/known-files/6310";
    fs::create_directories(root);
    assert(!WriteKnownGameFiles(root,6310,note));  // its EXE isn't there
    put(root+"/Game.EXE","MZ");
    assert(!WriteKnownGameFiles(root,70,note));  // not a listed game
    assert(WriteKnownGameFiles(root,6310,note)==1);
    assert(get(root+"/Game.overlay.ini")=="stretch=on\n"&&!fs::exists(root+"/Game.padmap.ini"));
    put(root+"/Game.overlay.ini","mine");
    assert(!WriteKnownGameFiles(root,6310,note)&&get(root+"/Game.overlay.ini")=="mine");
    // a pad map only, below the game's folder
    const std::string buckshot=home+"/known-files/2835570",program=buckshot+"/Buckshot Roulette_windows/Buckshot Roulette";
    put(program+".exe","MZ");
    assert(WriteKnownGameFiles(buckshot,2835570,note)==1&&!fs::exists(program+".overlay.ini"));
    assert(get(program+".padmap.ini")=="cross = mouse_left\nr2 = mouse_left\ntouchpad = mouse_left\n");
    assert(!WriteKnownGameFiles(buckshot,2835570,note));
    pass("known game files: overlay settings and pad map beside the EXE, only when missing");
  }
  {
    // Fallout: the launcher until it wrote FalloutPrefs.ini, then the game, Steam and GOG
    const std::string work=home+"/launcher-first",nv=work+"/22380";
    fs::create_directories(work);const auto cwd=fs::current_path();fs::current_path(work);
    put(nv+"/FalloutNVLauncher.exe","MZ");put(nv+"/falloutnv.exe","MZ");
    const KnownLauncherFirst* steam=KnownSteamLauncherFirst(22380);
    const KnownLauncherFirst* gog=KnownGogLauncherFirst(1454315831);
    assert(steam&&gog&&!KnownSteamLauncherFirst(1454315831)&&!KnownGogLauncherFirst(22380));
    assert(std::string(gog->launcher)=="FalloutLauncher.exe"&&std::string(KnownLaunchModeName(22380))=="online");
    ApplyLauncherFirst(nv,22380,note);assert(!ReadLaunchOverride(nv).set&&!LauncherFirstDone(*steam));  // Steam's entry: the launcher
    const std::string prefs=work+"/wine-prefix/drive_c/users/orbis/Documents/"+steam->prefs;
    fs::create_directories(fs::path(prefs).parent_path());put(prefs,"[General]\r\n");
    assert(LauncherFirstDone(*steam)&&!LauncherFirstDone(*gog));
    ApplyLauncherFirst(nv,22380,note);
    auto chosen=ReadLaunchOverride(nv);assert(chosen.set&&chosen.program=="falloutnv.exe");
    LaunchOverride mine;mine.set=true;mine.program="FalloutNVLauncher.exe";assert(WriteLaunchOverride(nv,mine));
    ApplyLauncherFirst(nv,22380,note);assert(ReadLaunchOverride(nv).program=="FalloutNVLauncher.exe");  // a chosen one stays
    ApplyLauncherFirst(nv,70,note);
    // a file the launcher wrote without 3D: not done, and the game this function chose gives way to the launcher again
    LaunchOverride game;game.set=true;game.program="FalloutNV.exe";
    const std::string bad="[Display]\r\nsD3DDevice=\"WineD3D DirectDraw Emulation\"\r\niSize W=1280\r\n";
    put(prefs,bad);assert(!LauncherFirstDone(*steam));
    ApplyLauncherFirst(nv,22380,note);assert(ReadLaunchOverride(nv).program=="FalloutNVLauncher.exe");
    assert(WriteLaunchOverride(nv,game));ApplyLauncherFirst(nv,22380,note);assert(!ReadLaunchOverride(nv).set);
    ApplyLauncherFirst(nv,22380,note);assert(!ReadLaunchOverride(nv).set);  // until the launcher wrote it well
    game.arguments="-x";assert(WriteLaunchOverride(nv,game));
    ApplyLauncherFirst(nv,22380,note);assert(ReadLaunchOverride(nv).arguments=="-x");  // the user's options stay
    game.arguments.clear();assert(WriteLaunchOverride(nv,game));fs::remove(nv+"/FalloutNVLauncher.exe");
    ApplyLauncherFirst(nv,22380,note);assert(ReadLaunchOverride(nv).set);  // no launcher to go back to
    put(prefs,"[Display]\r\nsD3DDevice=\"AMD Liverpool (PS4) (RADV BONAIRE)\"\r\n");assert(LauncherFirstDone(*steam));
    const std::string gog_prefs=work+"/wine-prefix/drive_c/users/orbis/Documents/"+gog->prefs;
    fs::create_directories(fs::path(gog_prefs).parent_path());put(gog_prefs,bad);assert(!LauncherFirstDone(*gog));
    fs::current_path(cwd);
    pass("launcher first: the game once the launcher wrote its settings file");
  }
  {
    // a local game's folder under Storage: a link is one file, never followed; stopped or gone midway is not ok
    const std::string root=home+"/measured";
    put(root+"/a.bin",std::string(1000,'a'));put(root+"/sub/deep/b.bin",std::string(234,'b'));put(home+"/outside.bin",std::string(5000,'c'));
    fs::create_symlink(home+"/outside.bin",root+"/link.bin");fs::create_directory_symlink(root,root+"/sub/loop");
    const auto all=MeasureGameFolder(root);
    assert(all.ok&&all.files==4&&all.folders==2&&all.bytes==1234);
    assert(!MeasureGameFolder(home+"/absent").ok);
    unsigned asked=0;
    assert(!MeasureGameFolder(root,[&]{return ++asked==2;}).ok&&asked==2);
    assert(!MeasureGameFolder(root,[&]{fs::remove_all(root);return false;}).ok);  // its drive unplugged
    pass("local game folder measured: links, stop, folder gone midway");
  }
  StorageTestHook({});fs::current_path("/");fs::remove_all(home);std::cout<<"Storage cases passed: "<<cases<<std::endl;
}
