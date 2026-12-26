// SAVE DEFAULTS.M
// Keeps the prefs, high scores, and saved games in NSUserDefaults.
// This file is part of Bugdom. https://github.com/jorio/bugdom
//
// Apple TV apps have no permanent storage for files: tvOS may clear their Caches folder
// whenever the app isn't running. It never clears NSUserDefaults.

#import <Foundation/Foundation.h>
#include "savedefaults.h"

static NSString* MakeKey(const char* name)
{
	return [@"Bugdom." stringByAppendingString:@(name)];
}

bool SaveDefaults_Read(const char* name, void* data, size_t size)
{
	NSData* saved = [NSUserDefaults.standardUserDefaults dataForKey:MakeKey(name)];

	if (!saved || saved.length != size)
		return false;

	[saved getBytes:data length:size];
	return true;
}

void SaveDefaults_Write(const char* name, const void* data, size_t size)
{
	[NSUserDefaults.standardUserDefaults setObject:[NSData dataWithBytes:data length:size] forKey:MakeKey(name)];
}

void SaveDefaults_Delete(const char* name)
{
	[NSUserDefaults.standardUserDefaults removeObjectForKey:MakeKey(name)];
}
