/*
 * See the LICENSE file at the top of the project tree for copyright
 * and license details.
 *
 * openi2pd: JNI entry points for the isolated IRC service.
 */

#pragma once

#include <jni.h>

extern "C"
{
	JNIEXPORT jboolean JNICALL Java_dev_uhden_i2pd_router_IrcNative_begin (
		JNIEnv *, jclass, jlong, jbyteArray, jint, jbyteArray, jbyteArray, jboolean) noexcept;
	JNIEXPORT jbyteArray JNICALL Java_dev_uhden_i2pd_router_IrcNative_exchange (
		JNIEnv *, jclass, jlong, jlong, jint, jbyteArray, jlong, jbyteArray, jbyteArray, jboolean) noexcept;
	JNIEXPORT void JNICALL Java_dev_uhden_i2pd_router_IrcNative_finish (JNIEnv *, jclass, jlong) noexcept;
}
