/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#import <UIKit/UIKit.h>
#include <os/log.h>
#include "probe.h"

@interface ProbeViewController : UIViewController
@property(nonatomic) UILabel *statusLabel;
@property(nonatomic) UIButton *runButton;
@property(nonatomic) BOOL startedFromLaunchArgument;
@end

@implementation ProbeViewController

- (void)viewDidLoad
{
    [super viewDidLoad];
    self.view.backgroundColor = UIColor.systemBackgroundColor;

    UILabel *heading = [[UILabel alloc] init];
    heading.text = @"CoreFP probe";
    heading.font = [UIFont preferredFontForTextStyle:UIFontTextStyleLargeTitle];
    heading.adjustsFontForContentSizeCategory = YES;

    self.statusLabel = [[UILabel alloc] init];
    self.statusLabel.text = @"Ready to test the Darwin loader and JNI entry point.";
    self.statusLabel.font = [UIFont preferredFontForTextStyle:UIFontTextStyleBody];
    self.statusLabel.adjustsFontForContentSizeCategory = YES;
    self.statusLabel.numberOfLines = 0;

    self.runButton = [UIButton buttonWithType:UIButtonTypeSystem];
    UIButtonConfiguration *configuration = [UIButtonConfiguration filledButtonConfiguration];
    configuration.title = @"Run CoreFP probe";
    self.runButton.configuration = configuration;
    [self.runButton addTarget:self action:@selector(runProbe) forControlEvents:UIControlEventTouchUpInside];

    UIStackView *content = [[UIStackView alloc] initWithArrangedSubviews:@[heading, self.statusLabel, self.runButton]];
    content.axis = UILayoutConstraintAxisVertical;
    content.spacing = 20;
    content.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:content];
    UILayoutGuide *safe = self.view.safeAreaLayoutGuide;
    [NSLayoutConstraint activateConstraints:@[
        [content.leadingAnchor constraintEqualToAnchor:safe.leadingAnchor constant:24],
        [content.trailingAnchor constraintEqualToAnchor:safe.trailingAnchor constant:-24],
        [content.topAnchor constraintEqualToAnchor:safe.topAnchor constant:24]
    ]];
}

- (void)viewDidAppear:(BOOL)animated
{
    [super viewDidAppear:animated];
    if (!self.startedFromLaunchArgument &&
        [NSProcessInfo.processInfo.arguments containsObject:@"--run-on-launch"]) {
        self.startedFromLaunchArgument = YES;
        [self runProbe];
    }
}

- (void)runProbe
{
    self.runButton.enabled = NO;
    self.statusLabel.text = @"Running probe…";
    NSString *path = [NSBundle.mainBundle.privateFrameworksPath stringByAppendingPathComponent:@"libCoreFPDarwin.dylib"];
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
        struct CoreFPProbeResult result;
        int rc = corefp_probe(path.fileSystemRepresentation, 1, &result);
        NSString *status;
        if (rc) {
            status = [NSString stringWithUTF8String:result.error];
        } else {
            status = [NSString stringWithFormat:@"Loaded by dyld\nJNI_OnLoad returned 0x%08x\nGetEnv requests  %u",
                      (unsigned)result.jni_version, result.env_requests];
        }
        os_log_with_type(OS_LOG_DEFAULT, OS_LOG_TYPE_DEFAULT,
                         "[CoreFPProbe] outcome=%{public}d JNI_OnLoad=0x%{public}08x GetEnv=%{public}u",
                         rc, (unsigned)result.jni_version, result.env_requests);
        dispatch_async(dispatch_get_main_queue(), ^{
            self.statusLabel.text = status;
            self.runButton.enabled = rc != 0;
        });
    });
}

@end

@interface CoreFPSceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(nonatomic) UIWindow *window;
@end

@implementation CoreFPSceneDelegate

- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)options
{
    (void)session;
    (void)options;
    if (![scene isKindOfClass:UIWindowScene.class]) return;
    self.window = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
    self.window.rootViewController = [[ProbeViewController alloc] init];
    [self.window makeKeyAndVisible];
}

@end

@interface CoreFPAppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation CoreFPAppDelegate
@end

int main(int argc, char *argv[])
{
    @autoreleasepool {
        return UIApplicationMain(argc, argv, nil, NSStringFromClass(CoreFPAppDelegate.class));
    }
}
