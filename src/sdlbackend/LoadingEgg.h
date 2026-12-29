// LoadingEgg.h -- hatching-egg loading animation (Android port,
// c2-android44, James: "add a loading animation in the center here
// until the game pops up" / "Hatching egg rocking side to side" /
// "Zeetures egg (pink egg logo) hatching/rocking").
//
// World loading blocks the native thread, so the animation cannot
// be drawn from here: it is a Java overlay on the UI thread
// (Creatures2Activity.LoadingEggView) that keeps rocking and
// cracking while the load runs. Native code only shows it once a
// world is chosen and hides it after gameplay's first frame.
// Off Android both calls are no-ops.
#pragma once

#include <string>

#ifdef __ANDROID__
#include "ZLog.h"

#include <SDL3/SDL_system.h>
#include <jni.h>
#endif

namespace loadingegg {

#ifdef __ANDROID__
inline void callJava(const char* method, const std::string* world) {
	JNIEnv* env = (JNIEnv*)SDL_GetAndroidJNIEnv();
	if (!env)
		return;
	jclass cls = env->FindClass("com/james/creatures2/Creatures2Activity");
	if (!cls) {
		env->ExceptionClear();
		zlog::logf("loading egg: activity class not found");
		return;
	}
	jmethodID mid = world ? env->GetStaticMethodID(cls, method, "(Ljava/lang/String;)V")
						  : env->GetStaticMethodID(cls, method, "()V");
	if (!mid) {
		env->ExceptionClear();
		zlog::logf("loading egg: %s not found", method);
		env->DeleteLocalRef(cls);
		return;
	}
	if (world) {
		jstring jworld = env->NewStringUTF(world->c_str());
		env->CallStaticVoidMethod(cls, mid, jworld);
		env->DeleteLocalRef(jworld);
	} else {
		env->CallStaticVoidMethod(cls, mid);
	}
	if (env->ExceptionCheck()) {
		env->ExceptionClear();
		zlog::logf("loading egg: %s threw", method);
	}
	env->DeleteLocalRef(cls);
}
#endif

inline void show(const std::string& world) {
#ifdef __ANDROID__
	zlog::logf("loading egg: show (%s)", world.c_str());
	callJava("showLoadingEgg", &world);
#else
	(void)world;
#endif
}

inline void hide() {
#ifdef __ANDROID__
	zlog::logf("loading egg: hide");
	callJava("hideLoadingEgg", nullptr);
#endif
}

} // namespace loadingegg
