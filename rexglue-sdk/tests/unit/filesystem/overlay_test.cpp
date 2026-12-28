#include <array>
#include <algorithm>
#include <thread>

#include "rex_test.h"
#include "filesystem/fixture.h"

namespace {
using namespace rex::filesystem;
using test::Fixture;
using test::ReadText;
using test::WriteHost;

std::shared_ptr<OverlayMountOptions> Policy(std::string base = "\\Base") {
  auto result = std::make_shared<OverlayMountOptions>();
  result->base_path = std::move(base);
  return result;
}

void MountOverlay(Fixture& fixture, std::string path, const std::filesystem::path& source,
                  std::shared_ptr<OverlayMountOptions> options) {
  REQUIRE(fixture.GetFileSystem().Mount({std::move(path), ProviderType::kOverlay, source,
      MountFlags::kNone, {}, std::move(options)}));
}

std::vector<std::string> Names(IFileSystem& fs, std::string_view path) {
  auto listing = fs.List(path, "");
  REQUIRE(listing);
  std::vector<std::string> result;
  while (auto entry = (*listing)->Next()) result.push_back(entry->name);
  std::ranges::sort(result);
  return result;
}
}

REX_TEST_CASE_METHOD(Fixture, "Overlay merges relative opens and excludes only source records",
                     "[filesystem][overlay]") {
  WriteHost(GetTemp()/"base/gen/Main.hdr", "base header");
  WriteHost(GetTemp()/"base/gen/base.ark", "base data");
  WriteHost(GetTemp()/"base/default.xex", "base executable");
  WriteHost(GetTemp()/"source/gen/main.HDR", "payload header");
  WriteHost(GetTemp()/"source/gen/patch.ark", "payload data");
  WriteHost(GetTemp()/"source/default.xex", "payload executable");
  WriteHost(GetTemp()/"source/hidden/sub/file", "hidden");
  WriteHost(GetTemp()/"base/hidden/visible", "fallback");
  REQUIRE(GetFileSystem().Mount({"\\Base",ProviderType::kHostDirectory,GetTemp()/"base",MountFlags::kNone,{}}));
  auto policy=Policy();
  policy->excluded_source_paths={"DEFAULT.XEX", "HIDDEN"};
  MountOverlay(*this,"\\Union",GetTemp()/"source",policy);
  // Mutation of the caller's policy cannot change the mounted view.
  policy->excluded_source_paths.clear();
  CHECK(ReadText(*Open("\\Union\\default.xex").file)=="base executable");
  CHECK(ReadText(*Open("\\Union\\gen\\MAIN.hdr").file)=="payload header");
  CHECK(Names(GetFileSystem(),"\\Union\\gen")==
      std::vector<std::string>{"base.ark","main.HDR","patch.ark"});
  CHECK_FALSE(GetFileSystem().Stat("\\Union\\hidden\\sub\\file"));
  CHECK(ReadText(*Open("\\Union\\hidden\\visible").file)=="fallback");
  auto dir=Open("\\Union\\gen");
  auto base=GetFileSystem().OpenRelative(*dir.file,"BASE.ark",{});
  REQUIRE(base);
  CHECK(ReadText(*base->file)=="base data");
  auto source=GetFileSystem().OpenRelative(*dir.file,"PATCH.ark",{});
  REQUIRE(source);
  CHECK(ReadText(*source->file)=="payload data");
  CHECK(source->file->GetInfo().absolute_path=="\\Union\\gen\\patch.ark");
}

REX_TEST_CASE_METHOD(Fixture, "Overlay root redirects create player files on a read only base",
                     "[filesystem][overlay]") {
  WriteHost(GetTemp()/"base/settings.bin", "base settings");
  WriteHost(GetTemp()/"source/settings.bin", "payload settings");
  WriteHost(GetTemp()/"base/sub/settings.bin", "nested settings");
  REQUIRE(GetFileSystem().Mount({"\\Base",ProviderType::kHostDirectory,GetTemp()/"base",MountFlags::kNone,{}}));
  auto policy=Policy();
  policy->redirect_root=GetTemp()/"player";
  policy->redirected_paths={"settings.bin"};
  MountOverlay(*this,"\\Union",GetTemp()/"source",policy);
  CHECK_FALSE(GetFileSystem().Stat("\\Union\\settings.bin"));
  CHECK(ReadText(*Open("\\Union\\sub\\settings.bin").file)=="nested settings");
  auto saved=Open("\\Union\\SETTINGS.bin",{.disposition=Disposition::kCreate,
      .access=Access::kAllAccess});
  const std::array<rex::u8,4> data{'s','a','v','e'};
  REQUIRE(saved.file->Write(data,0));
  REQUIRE(saved.file->Flush());
  saved.file->Refresh();
  CHECK(saved.file->GetInfo().size==4);
  saved.file.reset();
  CHECK(ReadText(*Open("\\Union\\settings.BIN").file)=="save");
  auto denied=GetFileSystem().Open("\\Union\\ordinary.bin",{
      .disposition=Disposition::kCreate,.access=Access::kWriteAccess});
  REQUIRE_FALSE(denied);
  CHECK(CodeOf(denied.error())==FileSystemError::kAccessDenied);
  CHECK_FALSE(std::filesystem::exists(GetTemp()/"base/ordinary.bin"));
  auto replaced=Open("\\Union\\settings.bin",{
      .disposition=Disposition::kOverwrite,.access=Access::kWriteAccess});
  replaced.file->Refresh();
  CHECK(replaced.file->GetInfo().size==0);
  CHECK(ReadText(*Open("\\Base\\settings.bin").file)=="base settings");
}

REX_TEST_CASE_METHOD(Fixture, "Overlay refuses payload mutation while allowing base creation",
                     "[filesystem][overlay]") {
  WriteHost(GetTemp()/"base/shared.bin", "base");
  WriteHost(GetTemp()/"source/shared.bin", "payload");
  WriteHost(GetTemp()/"base/gen/base.bin", "base data");
  WriteHost(GetTemp()/"source/gen/extra.bin", "payload data");
  REQUIRE(GetFileSystem().Mount({"\\Base",ProviderType::kHostDirectory,GetTemp()/"base",
      MountFlags::kWritable,{}}));
  MountOverlay(*this,"\\Union",GetTemp()/"source",Policy());
  auto read=Open("\\Union\\shared.bin",{.access=Access::kAllAccess});
  CHECK_FALSE(rex::HasFlags(read.file->GetAccess(),Access::kWriteData));
  const std::array<rex::u8,1> data{'!'};
  CHECK_FALSE(read.file->Write(data,0));
  CHECK_FALSE(read.file->SetLength(0));
  read.file.reset();
  for (auto disposition : {Disposition::kOverwrite,Disposition::kOverwriteIf,Disposition::kSupersede}) {
    auto changed=GetFileSystem().Open("\\Union\\shared.bin",{
        .disposition=disposition,.access=Access::kAllAccess});
    REQUIRE_FALSE(changed);
    CHECK(CodeOf(changed.error())==FileSystemError::kAccessDenied);
  }
  CHECK(ReadText(*Open("\\Base\\shared.bin").file)=="base");
  CHECK(ReadText(*Open("\\Union\\shared.bin").file)=="payload");
  auto created=Open("\\Union\\gen\\new.bin",{.disposition=Disposition::kCreate,
      .access=Access::kAllAccess});
  REQUIRE(created.file->Write(data,0));
  created.file.reset();
  CHECK(std::filesystem::exists(GetTemp()/"base/gen/new.bin"));
  CHECK_FALSE(std::filesystem::exists(GetTemp()/"source/gen/new.bin"));
  REQUIRE(GetFileSystem().Rename("\\Union\\gen\\new.bin","\\Union\\gen\\renamed.bin",false));
  CHECK(ReadText(*Open("\\Union\\gen\\renamed.bin").file)=="!");
  REQUIRE(GetFileSystem().Remove("\\Union\\gen\\renamed.bin"));
  CHECK_FALSE(GetFileSystem().Stat("\\Union\\gen\\renamed.bin"));
}

REX_TEST_CASE_METHOD(Fixture, "Nested overlays pin their base across unmount replacement and clear",
                     "[filesystem][overlay]") {
  WriteHost(GetTemp()/"base/dir/base.bin", "old base");
  WriteHost(GetTemp()/"source/dir/source.bin", "source");
  WriteHost(GetTemp()/"generated/dir/generated.bin", "generated");
  WriteHost(GetTemp()/"replacement/dir/base.bin", "replacement");
  REQUIRE(GetFileSystem().Mount({"\\Base",ProviderType::kHostDirectory,GetTemp()/"base",MountFlags::kNone,{}}));
  MountOverlay(*this,"\\First",GetTemp()/"source",Policy());
  MountOverlay(*this,"\\Last",GetTemp()/"generated",Policy("\\First"));
  auto root=Open("\\Last\\dir");
  auto held=Open("\\Last\\dir\\base.bin");
  auto listing=root.file->List("");
  REQUIRE(listing);
  REQUIRE(GetFileSystem().Unmount("\\First"));
  REQUIRE(GetFileSystem().Unmount("\\Base"));
  REQUIRE(GetFileSystem().Mount({"\\Base",ProviderType::kHostDirectory,GetTemp()/"replacement",MountFlags::kNone,{}}));
  CHECK(ReadText(*Open("\\Base\\dir\\base.bin").file)=="replacement");
  CHECK(ReadText(*held.file)=="old base");
  CHECK(Names(GetFileSystem(),"\\Last\\dir")==
      std::vector<std::string>{"base.bin","generated.bin","source.bin"});
  GetFileSystem().Clear();
  std::thread reader([&] { CHECK(ReadText(*held.file)=="old base"); });
  reader.join();
  auto source=GetFileSystem().OpenRelative(*root.file,"source.bin",{});
  REQUIRE(source);
  CHECK(ReadText(*source->file)=="source");
  auto generated=GetFileSystem().OpenRelative(*root.file,"generated.bin",{});
  REQUIRE(generated);
  CHECK(ReadText(*generated->file)=="generated");
  std::vector<std::string> names;
  while(auto entry=(*listing)->Next())names.push_back(entry->name);
  std::ranges::sort(names);
  CHECK(names==std::vector<std::string>{"base.bin","generated.bin","source.bin"});
}

REX_TEST_CASE_METHOD(Fixture, "Overlay validates policies before mounting a view",
                     "[filesystem][overlay]") {
  WriteHost(GetTemp()/"base/exists", "base");
  REQUIRE(GetFileSystem().Mount({"\\Base",ProviderType::kHostDirectory,GetTemp()/"base",MountFlags::kNone,{}}));
  CHECK_FALSE(GetFileSystem().Mount({"\\MissingPolicy",ProviderType::kOverlay,{},MountFlags::kNone,{}}));
  auto invalid=Policy();
  invalid->redirect_root=GetTemp()/"player";
  for(const auto& name : {"nested/file","..","bad:name"}) {
    invalid->redirected_paths={name};
    CHECK_FALSE(GetFileSystem().Mount({"\\Invalid",ProviderType::kOverlay,{},MountFlags::kNone,{},invalid}));
  }
  CHECK_FALSE(GetFileSystem().Mount({"\\UnknownBase",ProviderType::kOverlay,{},MountFlags::kNone,{},Policy("\\Absent")}));
  MountOverlay(*this,"\\EmptySource",{},Policy());
  CHECK(ReadText(*Open("\\EmptySource\\exists").file)=="base");
}
