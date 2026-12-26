// SCENE TVOS.M
// Shows SDL's window on tvOS.
// This file is part of Bugdom. https://github.com/jorio/bugdom
//
// tvOS 27 stops apps that don't use UIKit's scene lifecycle as soon as they start. SDL 3.2.8 doesn't
// know about scenes: it makes a window that belongs to no scene, so it wouldn't appear on screen.
//
// So, Info.plist names BugdomSceneDelegate as the delegate of the app's only scene. Once the scene
// is connected, AttachWindowToScene moves SDL's window into it.
//
// SDL also expects to hear from UIKit when the app goes to the background and back, but UIKit
// only tells the scene's delegate, so BugdomSceneDelegate passes it on.

#import <UIKit/UIKit.h>
#import <objc/runtime.h>
#include "scene_tvos.h"

static UIWindowScene* gWindowScene = nil;

static NSMutableSet<UIPress*>* gPassedOnPresses = nil;
static IMP gSDLPressesBegan;
static IMP gSDLPressesEnded;
static IMP gSDLPressesCancelled;

@interface BugdomSceneDelegate : UIResponder <UIWindowSceneDelegate>
@property (strong, nonatomic) UIWindow* window;
@end

@implementation BugdomSceneDelegate

- (void)scene:(UIScene*)scene willConnectToSession:(UISceneSession*)session options:(UISceneConnectionOptions*)options
{
	(void) session;
	(void) options;

	if ([scene isKindOfClass:[UIWindowScene class]])
	{
		gWindowScene = (UIWindowScene*) scene;
	}
}

- (void)sceneWillResignActive:(UIScene*)scene
{
	(void) scene;
	SDL_OnApplicationWillEnterBackground();
}

- (void)sceneDidEnterBackground:(UIScene*)scene
{
	(void) scene;
	SDL_OnApplicationDidEnterBackground();
}

- (void)sceneWillEnterForeground:(UIScene*)scene
{
	(void) scene;
	SDL_OnApplicationWillEnterForeground();
}

- (void)sceneDidBecomeActive:(UIScene*)scene
{
	(void) scene;
	SDL_OnApplicationDidEnterForeground();
}

@end

#pragma mark - Menu button

// tvOS goes to the Home Screen when no view handles a press of the Menu button. SDL's view handles
// every press, so replace its methods with ours: they call SDL's, then pass the Menu button on to
// the next responder if the game says so.

typedef void (*PressesMethod)(id, SEL, NSSet<UIPress*>*, UIPressesEvent*);

static NSSet<UIPress*>* TakePassedOnPresses(NSSet<UIPress*>* presses)
{
	NSMutableSet<UIPress*>* taken = [presses mutableCopy];
	[taken intersectSet:gPassedOnPresses];
	[gPassedOnPresses minusSet:taken];
	return taken;
}

static void PressesBegan(UIResponder* self, SEL cmd, NSSet<UIPress*>* presses, UIPressesEvent* event)
{
	((PressesMethod) gSDLPressesBegan)(self, cmd, presses, event);

	if (!DoesMenuButtonGoHome())
		return;

	NSMutableSet<UIPress*>* menuPresses = [NSMutableSet set];
	for (UIPress* press in presses)
	{
		// The Simulator sends the Mac's Escape key instead of Menu
		if (press.type == UIPressTypeMenu || press.key.keyCode == UIKeyboardHIDUsageKeyboardEscape)
			[menuPresses addObject:press];
	}

	if (menuPresses.count > 0)
	{
		[gPassedOnPresses unionSet:menuPresses];
		[self.nextResponder pressesBegan:menuPresses withEvent:event];
	}
}

static void PressesEnded(UIResponder* self, SEL cmd, NSSet<UIPress*>* presses, UIPressesEvent* event)
{
	((PressesMethod) gSDLPressesEnded)(self, cmd, presses, event);

	NSSet<UIPress*>* menuPresses = TakePassedOnPresses(presses);
	if (menuPresses.count > 0)
		[self.nextResponder pressesEnded:menuPresses withEvent:event];
}

static void PressesCancelled(UIResponder* self, SEL cmd, NSSet<UIPress*>* presses, UIPressesEvent* event)
{
	((PressesMethod) gSDLPressesCancelled)(self, cmd, presses, event);

	NSSet<UIPress*>* menuPresses = TakePassedOnPresses(presses);
	if (menuPresses.count > 0)
		[self.nextResponder pressesCancelled:menuPresses withEvent:event];
}

// UIKit drops key presses if no view is the first responder, and SDL doesn't make its view one.
// SDL also replaces its view when SDL_GPU claims the window, so do this for every new view.

static BOOL CanBecomeFirstResponder(id self, SEL cmd)
{
	(void) self;
	(void) cmd;
	return YES;
}

static void DidMoveToWindow(UIView* self, SEL cmd)
{
	(void) cmd;
	if (self.window)
		[self becomeFirstResponder];
}

static void PassOnMenuButton(void)
{
	Class view = NSClassFromString(@"SDL_uikitview");

	if (!view || gPassedOnPresses)
		return;

	gPassedOnPresses = [NSMutableSet set];

	// These are SDL's own methods, or UIView's for those that SDL doesn't have
	gSDLPressesBegan		= class_getMethodImplementation(view, @selector(pressesBegan:withEvent:));
	gSDLPressesEnded		= class_getMethodImplementation(view, @selector(pressesEnded:withEvent:));
	gSDLPressesCancelled	= class_getMethodImplementation(view, @selector(pressesCancelled:withEvent:));

	class_replaceMethod(view, @selector(pressesBegan:withEvent:), (IMP) PressesBegan, "v@:@@");
	class_replaceMethod(view, @selector(pressesEnded:withEvent:), (IMP) PressesEnded, "v@:@@");
	class_replaceMethod(view, @selector(pressesCancelled:withEvent:), (IMP) PressesCancelled, "v@:@@");

	class_replaceMethod(view, @selector(canBecomeFirstResponder), (IMP) CanBecomeFirstResponder, "B@:");
	class_replaceMethod(view, @selector(didMoveToWindow), (IMP) DidMoveToWindow, "v@:");
}

#pragma mark - Window

bool AttachWindowToScene(SDL_Window* window)
{
	// UIKit may connect the scene after SDL has called our main function. Give it up to 3 seconds.
	for (int i = 0; !gWindowScene && i < 300; i++)
	{
		CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.01, true);
	}

	if (!gWindowScene)
	{
		SDL_Log("%s: no scene", __func__);
		return false;
	}

	SDL_PropertiesID properties = SDL_GetWindowProperties(window);
	UIWindow* uiWindow = (__bridge UIWindow*) SDL_GetPointerProperty(properties, SDL_PROP_WINDOW_UIKIT_WINDOW_POINTER, NULL);

	if (!uiWindow)
	{
		SDL_Log("%s: no UIWindow", __func__);
		return false;
	}

	uiWindow.windowScene = gWindowScene;
	uiWindow.frame = gWindowScene.coordinateSpace.bounds;
	[uiWindow makeKeyAndVisible];

	PassOnMenuButton();
	[uiWindow.rootViewController.view becomeFirstResponder];

	return true;
}
