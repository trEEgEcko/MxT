/* jni_bridge.c - thin glue between MainActivity.java and src/host.c */
#include <jni.h>
#include <android/log.h>
#include "host.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "MxT", __VA_ARGS__)

JNIEXPORT jint JNICALL Java_com_mxt_manxtt_MainActivity_nativeStart(JNIEnv *env, jobject o, jstring path) {
    const char *p = (*env)->GetStringUTFChars(env, path, 0);
    LOG("start %s", p);
    int rc = mxt_host_start(p);
    (*env)->ReleaseStringUTFChars(env, path, p);
    return rc;
}

/* returns the frame counter (0 = no picture yet); out[0]=w, out[1]=h, then w*h ARGB pixels */
JNIEXPORT jlong JNICALL Java_com_mxt_manxtt_MainActivity_nativeFrame(JNIEnv *env, jobject o, jintArray out) {
    static uint32_t buf[2 + 1024 * 768];
    uint32_t n = mxt_host_frame(buf);
    if (n) (*env)->SetIntArrayRegion(env, out, 0, 2 + buf[0] * buf[1], (const jint *)buf);
    return (jlong)n;
}

JNIEXPORT void JNICALL Java_com_mxt_manxtt_MainActivity_nativeKey(JNIEnv *env, jobject o, jint scan, jboolean down) {
    mxt_host_key(scan, down);
}

/* null while the game runs, otherwise the reason it stopped */
JNIEXPORT jstring JNICALL Java_com_mxt_manxtt_MainActivity_nativeStopped(JNIEnv *env, jobject o) {
    char r[200];
    if (mxt_host_running(r, sizeof r)) return 0;
    return (*env)->NewStringUTF(env, r);
}

JNIEXPORT void JNICALL Java_com_mxt_manxtt_MainActivity_nativeMouseMove(JNIEnv *env, jobject o, jint x, jint y) {
    mxt_host_mouse_move(x, y);
}
JNIEXPORT void JNICALL Java_com_mxt_manxtt_MainActivity_nativeMouseButton(JNIEnv *env, jobject o, jint b, jboolean down) {
    mxt_host_mouse_button(b, down);
}

JNIEXPORT jboolean JNICALL Java_com_mxt_manxtt_MainActivity_nativeRacing(JNIEnv *env, jobject o) {
    return mxt_host_racing() ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_com_mxt_manxtt_MainActivity_nativeProf(JNIEnv *env, jobject o) {
    mxt_host_prof();
}
