// SPDX-License-Identifier: GPL-2.0-only
#include "platform/ios_importer.h"

#include <atomic>
#include <stdexcept>

#include "import_session.h"
#include "localization/catalog.h"
#include "platform/ios_startup.h"
#include "platform/ios_ultimate_download.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

// The packager checks this linked identity against the requested IPA mode.
extern "C" __attribute__((used, visibility("default")))
const char rb_blitz_ios_importer_identity[] = "RB_BLITZ_IOS_IMPORTER_V1";

namespace {
namespace setup = rb_blitz::installer::ios;
namespace portable = rb_blitz::installer::portable;
std::atomic<bool> g_ultimate{false};
bool g_completed_setup = false;  // UIKit thread only.

enum class Work { kProbe, kInstall };

struct ImportState {
  std::atomic<bool> alive{true}, cancelled{false};
  std::unique_ptr<setup::ImportSession> session;
  std::function<void()> ready;
};

bool ReadSource(NSURL* source, NSFileCoordinator* coordinator, std::string* error,
                const std::function<bool(const std::filesystem::path&)>& read) {
  if (!source) return read({});
  const BOOL scoped = [source startAccessingSecurityScopedResource];
  @try {
    __block bool success = false;
    NSError* coordination_error = nil;
    [coordinator coordinateReadingItemAtURL:source options:0 error:&coordination_error
        byAccessor:^(NSURL* readable) {
          if (const char* path = readable.fileSystemRepresentation) success = read(path);
        }];
    if (coordination_error) *error = coordination_error.localizedDescription.UTF8String;
    return success && !coordination_error;
  } @finally {
    if (scoped) [source stopAccessingSecurityScopedResource];
  }
}
}

@interface RBBlitzImportController : RBBlitzStartupPanel <UIDocumentPickerDelegate> {
 @public
  std::shared_ptr<ImportState> state;
}
@property(nonatomic, strong) UIWindow* setupWindow;
@property(nonatomic, strong) UIButton* cancel;
@property(nonatomic, strong) NSFileCoordinator* sourceCoordinator;
@property(nonatomic, strong) NSURL* retailSource;
@property(nonatomic, strong) NSURL* ultimateSource;
@property(nonatomic) Work lastWork;
@property(nonatomic) setup::UltimateChoice choice;
@property(nonatomic) BOOL busy;
@property(nonatomic) BOOL baseReady;
@property(nonatomic) BOOL pickingUltimate;
@property(nonatomic) BOOL waitingForActivation;
@property(nonatomic) UIBackgroundTaskIdentifier backgroundTask;
- (void)checkExisting;
- (void)close;
@end

@implementation RBBlitzImportController
- (void)viewDidLoad {
  [super viewDidLoad];
  self.overrideUserInterfaceStyle = UIUserInterfaceStyleDark;
  self.heading.text = IOSStartupText("recomp.xbox.setup.title");
}

- (void)showSetupWindow {
  UIWindowScene* windowScene = IOSStartupScene();
  UIWindow* window = windowScene ? [[UIWindow alloc] initWithWindowScene:windowScene]
                               : [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
  window.backgroundColor = UIColor.blackColor;
  window.rootViewController = self;
  self.setupWindow = window;
  [window makeKeyAndVisible];
}

- (void)setMessage:(NSString*)message detail:(NSString*)detail {
  self.message.text = message;
  self.message.hidden = !message.length;
  self.detail.text = detail;
  self.detail.hidden = !detail.length;
}

- (void)showSources {
  self.retailSource = nil;
  self.ultimateSource = nil;
  self.heading.text = IOSStartupText("recomp.xbox.setup.title");
  [self hideProgress];
  [self clearActions];
  [self setMessage:IOSStartupText("recomp.setup.ios_import_detail")
            detail:self.baseReady ? IOSStartupText("recomp.setup.base_preserved") : nil];
  if (self.baseReady)
    [self addAction:IOSStartupText("recomp.setup.continue") selector:@selector(showOffer)];
  [self addAction:IOSStartupText("recomp.setup.choose_game_file") selector:@selector(pickGameFile)];
  [self addAction:IOSStartupText("recomp.setup.choose_game_folder") selector:@selector(pickGameFolder)];
}

- (void)showOffer {
  self.heading.text = IOSStartupText("recomp.xbox.setup.title");
  [self hideProgress];
  [self clearActions];
  [self setMessage:IOSStartupText("recomp.setup.offer_ultimate_mobile") detail:nil];
  [self addAction:IOSStartupText("recomp.setup.download_ultimate") selector:@selector(downloadUltimate)];
  [self addAction:IOSStartupText("recomp.setup.skip_ultimate") selector:@selector(skipUltimate)];
  [self addAction:IOSStartupText("recomp.setup.install_ultimate_manually") selector:@selector(showManualUltimate)];
  [self addAction:IOSStartupText("recomp.setup.back") selector:@selector(showSources)];
}

- (void)showManualUltimate {
  self.heading.text = IOSStartupText("recomp.setup.install_ultimate_manually");
  [self hideProgress];
  [self clearActions];
  [self setMessage:nil detail:nil];
  [self addAction:IOSStartupText("recomp.setup.choose_ultimate_zip") selector:@selector(pickUltimateFile)];
  [self addAction:IOSStartupText("recomp.setup.choose_ultimate_folder") selector:@selector(pickUltimateFolder)];
  [self addAction:IOSStartupText("recomp.setup.back") selector:@selector(showOffer)];
}

- (void)showFailure:(NSString*)error canceled:(BOOL)canceled {
  [self hideProgress];
  [self clearActions];
  [self setMessage:IOSStartupText(canceled ? "recomp.setup.game_setup_canceled" : "recomp.setup.setup_failed")
            detail:canceled ? nil : error];
  const bool retryable = self.baseReady || self.retailSource;
  if (retryable) [self addAction:IOSStartupText("recomp.setup.retry") selector:@selector(retry)];
  if (retryable && self.lastWork == Work::kInstall && self.choice != setup::UltimateChoice::kSkip)
    [self addAction:IOSStartupText("recomp.setup.skip_ultimate") selector:@selector(skipUltimate)];
  if (retryable && self.lastWork == Work::kInstall)
    [self addAction:IOSStartupText("recomp.setup.mobile_options") selector:@selector(showOffer)];
  [self addAction:IOSStartupText("recomp.setup.back") selector:@selector(showSources)];
}

- (void)beginBackgroundWork {
  self.busy = YES;
  state->cancelled = false;
  auto shared = state;
  __weak RBBlitzImportController* weakSelf = self;
  self.backgroundTask = [UIApplication.sharedApplication beginBackgroundTaskWithName:@"Prepare Rock Band Blitz"
      expirationHandler:^{
        shared->cancelled = true;
        [weakSelf.sourceCoordinator cancel];
        [weakSelf endBackgroundTask];
      }];
}

- (void)endBackgroundTask {
  if (self.backgroundTask != UIBackgroundTaskInvalid) {
    const UIBackgroundTaskIdentifier task = self.backgroundTask;
    self.backgroundTask = UIBackgroundTaskInvalid;
    [UIApplication.sharedApplication endBackgroundTask:task];
  }
}

- (void)endWork {
  [self endBackgroundTask];
  self.busy = NO;
  self.sourceCoordinator = nil;
  self.cancel = nil;
}

- (void)cancelWork {
  state->cancelled = true;
  [self.sourceCoordinator cancel];
  self.cancel.enabled = NO;
  self.message.text = IOSStartupText("recomp.setup.canceling");
}

- (portable::ImportCallbacks)callbacks {
  auto shared = state;
  __weak RBBlitzImportController* weakSelf = self;
  portable::ImportCallbacks callbacks;
  callbacks.translate = rb_blitz::localization::Text;
  callbacks.cancelled = [shared] { return shared->cancelled.load() || !shared->alive.load(); };
  callbacks.progress = [weakSelf, shared](int percent, std::string_view detail) {
    NSString* message = IOSStartupString(detail);
    dispatch_async(dispatch_get_main_queue(), ^{
      RBBlitzImportController* controller = weakSelf;
      if (!controller.busy || !shared->alive || shared->cancelled) return;
      controller.message.text = message;
      if (percent < 0) [controller showIndeterminateProgress];
      else [controller showProgress:float(percent) / 100];
    });
  };
  return callbacks;
}

- (void)checkExisting {
  [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(applicationBecameActive:)
      name:UIApplicationDidBecomeActiveNotification object:nil];
  [self beginBackgroundWork];
  auto shared = state;
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    std::string error;
    bool ready = false;
    try {
      ready = shared->session->Open(&error);
    } catch (const std::exception& exception) { error = exception.what(); }
    const bool base = shared->session->BaseReady();
    dispatch_async(dispatch_get_main_queue(), ^{
      [self endWork];
      if (!shared->alive) return;
      self.baseReady = base;
      if (ready) {
        g_ultimate = shared->session->Choice() != setup::UltimateChoice::kSkip;
        [self requestLaunch];
        return;
      }

      // Only create a setup window when the import needs user action.
      [self loadViewIfNeeded];
      if (base) {
        [self showOffer];
      } else {
        [self showSources];
        std::error_code ec;
        if (!error.empty() && std::filesystem::exists(shared->session->GameRoot(), ec)) {
          self.detail.text = IOSStartupString(error);
          self.detail.hidden = NO;
        }
      }
      [self showSetupWindow];
    });
  });
}

- (void)pick:(BOOL)ultimate folder:(BOOL)folder {
  if (self.busy || self.presentedViewController) return;
  self.pickingUltimate = ultimate;
  // Open in place so the worker can read cloud-backed and extensionless packages.
  UIDocumentPickerViewController* picker = [[UIDocumentPickerViewController alloc]
      initForOpeningContentTypes:@[folder ? UTTypeFolder : UTTypeItem] asCopy:NO];
  picker.delegate = self;
  picker.allowsMultipleSelection = NO;
  picker.modalPresentationStyle = UIModalPresentationFormSheet;
  [self presentViewController:picker animated:YES completion:nil];
}

- (void)pickGameFile { [self pick:NO folder:NO]; }
- (void)pickGameFolder { [self pick:NO folder:YES]; }
- (void)pickUltimateFile { [self pick:YES folder:NO]; }
- (void)pickUltimateFolder { [self pick:YES folder:YES]; }

- (void)documentPicker:(UIDocumentPickerViewController*)controller didPickDocumentsAtURLs:(NSArray<NSURL*>*)urls {
  if (!urls.count || self.busy) return;
  if (self.pickingUltimate) {
    self.ultimateSource = urls.firstObject;
    self.choice = setup::UltimateChoice::kLocal;
    [self runWork:Work::kInstall];
  } else {
    self.retailSource = urls.firstObject;
    [self runWork:Work::kProbe];
  }
}

- (void)skipUltimate {
  self.choice = setup::UltimateChoice::kSkip;
  self.ultimateSource = nil;
  [self runWork:Work::kInstall];
}
- (void)downloadUltimate {
  self.choice = setup::UltimateChoice::kDownload;
  self.ultimateSource = nil;
  [self runWork:Work::kInstall];
}
- (void)retry { [self runWork:self.lastWork]; }

- (void)runWork:(Work)work {
  if (self.busy) return;
  self.lastWork = work;
  NSURL* retail = self.retailSource;
  NSURL* ultimate = self.ultimateSource;
  const auto choice = self.choice;
  const bool needs_base = !self.baseReady || retail != nil;
  NSFileCoordinator* coordinator = [[NSFileCoordinator alloc] initWithFilePresenter:nil];
  self.sourceCoordinator = coordinator;
  [self beginBackgroundWork];
  self.heading.text = IOSStartupText("recomp.xbox.setup.title");
  [self setMessage:IOSStartupText(work == Work::kProbe ? "recomp.setup.checking_setup" : "recomp.setup.installing_data")
            detail:nil];
  [self clearActions];
  [self showIndeterminateProgress];
  self.cancel = [self addAction:IOSStartupText("recomp.setup.cancel") selector:@selector(cancelWork)];
  auto shared = state;
  const auto callbacks = [self callbacks];
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    std::string error, warning;
    bool success = false, imported_base = false;
    try {
      if (work == Work::kProbe) {
        success = ReadSource(retail, coordinator, &error, [&](const auto& path) {
          return shared->session->ProbeSource(path, &error);
        }) && !callbacks.cancelled();
      } else {
        if (needs_base) {
          imported_base = ReadSource(retail, coordinator, &error, [&](const auto& path) {
            return shared->session->ImportSource(path, callbacks, &error);
          });
        }
        success = !needs_base || imported_base;
        if (success) {
          const auto phase = choice == setup::UltimateChoice::kSkip ? "recomp.setup.verifying_import" :
              choice == setup::UltimateChoice::kLocal ? "recomp.setup.installing_ultimate" :
                                                       "recomp.setup.downloading_ultimate";
          callbacks.progress(-1, rb_blitz::localization::Text(phase));
          success = ReadSource(ultimate, coordinator, &error, [&](const auto& path) {
            return shared->session->Finish(choice, path, callbacks, &warning, &error);
          });
        }
      }
    } catch (const std::exception& exception) { error = exception.what(); }
    const bool base = shared->session->BaseReady();
    dispatch_async(dispatch_get_main_queue(), ^{
      [self endWork];
      if (!shared->alive) return;
      self.baseReady = base;
      if (imported_base && base) self.retailSource = nil;
      if (!success) [self showFailure:IOSStartupString(error) canceled:shared->cancelled.load()];
      else if (work == Work::kProbe) [self showOffer];
      else {
        g_completed_setup = true;
        g_ultimate = shared->session->Choice() != setup::UltimateChoice::kSkip;
        [self showReady:IOSStartupString(warning)];
      }
    });
  });
}

- (void)showReady:(NSString*)warning {
  [self hideProgress];
  [self clearActions];
  [self setMessage:IOSStartupText("recomp.setup.mobile_installed") detail:warning];
  [self addAction:IOSStartupText("recomp.xbox.setup.start_game") selector:@selector(requestLaunch)];
  if (!warning.length) {
    __weak RBBlitzImportController* weakSelf = self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 8 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{
      if (RBBlitzImportController* controller = weakSelf; controller && controller->state->alive)
        [controller requestLaunch];
    });
  }
}

- (void)requestLaunch {
  self.waitingForActivation = YES;
  [self applicationBecameActive:nil];
}

- (void)applicationBecameActive:(NSNotification*)notification {
  if (!self.waitingForActivation || !state->alive ||
      UIApplication.sharedApplication.applicationState != UIApplicationStateActive) return;
  self.waitingForActivation = NO;
  if (state->ready) state->ready();
}

- (void)close {
  [NSNotificationCenter.defaultCenter removeObserver:self];
  state->alive = false;
  state->cancelled = true;
  [self.sourceCoordinator cancel];
  state->ready = {};
  [self endWork];
  if (self.setupWindow) {
    [self dismissViewControllerAnimated:NO completion:nil];
    self.setupWindow.hidden = YES;
    self.setupWindow.rootViewController = nil;
    self.setupWindow = nil;
  }
}
@end

namespace rb_blitz::platform {
std::filesystem::path IOSImportedGameRoot() {
  NSURL* support = [NSFileManager.defaultManager URLForDirectory:NSApplicationSupportDirectory
      inDomain:NSUserDomainMask appropriateForURL:nil create:YES error:nil];
  if (!support) throw std::runtime_error("Cannot locate Application Support for the game import");
  return std::filesystem::path(support.fileSystemRepresentation) / "Rock Band Blitz" / "imported-game";
}
bool IOSImportUsesUltimate() { return g_ultimate.load(); }
bool IOSImportCompletedSetup() { return g_completed_setup; }
namespace {
class Importer final : public IOSImporter {
 public:
  explicit Importer(RBBlitzImportController* controller) : controller_(controller) {}
  ~Importer() override { [controller_ close]; }
  bool PrepareLaunch() override {
    if (UIApplication.sharedApplication.applicationState == UIApplicationStateActive) return true;
    [controller_ requestLaunch];
    return false;
  }
 private:
  RBBlitzImportController* __strong controller_;
};
}
std::unique_ptr<IOSImporter> StartIOSImporter(std::function<void()> ready) {
  auto shared = std::make_shared<ImportState>();
  auto config = setup::EmbeddedImportSessionConfig();
  config.ultimate.download = DownloadIOSUltimate;
  const auto root = IOSImportedGameRoot();
  std::filesystem::create_directories(root.parent_path());
  NSURL* directory = [NSURL fileURLWithFileSystemRepresentation:root.parent_path().c_str()
      isDirectory:YES relativeToURL:nil];
  [directory setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:nil];
  shared->session = std::make_unique<setup::ImportSession>(root, std::move(config));
  shared->ready = std::move(ready);
  RBBlitzImportController* controller = [RBBlitzImportController new];
  controller->state = shared;
  [controller checkExisting];
  return std::make_unique<Importer>(controller);
}
}  // namespace rb_blitz::platform
