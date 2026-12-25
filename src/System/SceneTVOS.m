// SCENE TVOS.M
// Shows SDL's window on tvOS.
// This file is part of Bugdom. https://github.com/jorio/bugdom
//
// tvOS 27 stops apps that don't use UIKit's scene lifecycle as soon as they start. SDL 3.2.8 doesn't
// know about scenes: it makes a window that belongs to no scene, so it wouldn't appear on screen.
//
// So, Info.plist names BugdomSceneDelegate as the delegate of the app's only scene. Once the scene
// is connected, AttachWindowToScene moves SDL's window into it.

#import <UIKit/UIKit.h>
#include "scene_tvos.h"

static UIWindowScene* gWindowScene = nil;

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

@end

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

	return true;
}
