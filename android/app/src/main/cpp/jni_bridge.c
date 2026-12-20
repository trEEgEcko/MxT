/* jni_bridge.c - thin glue between MainActivity.java and src/host.c */
#include <jni.h>
#include <android/log.h>
#include <aaudio/AAudio.h>
#include "host.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "MxT", __VA_ARGS__)


/* ---- audio: AAudio output stream (44100 Hz stereo S16) fed by mxt_audio_mix() ---- */
static AAudioStream *au_stream;
static volatile int au_failed;
static aaudio_data_callback_result_t au_data(AAudioStream *st, void *user, void *data, int32_t frames) {
    (void)st; (void)user;
    mxt_audio_mix((int16_t *)data, (uint32_t)frames);
    return AAUDIO_CALLBACK_RESULT_CONTINUE;
}
static void au_error(AAudioStream *st, void *user, aaudio_result_t err) { (void)st; (void)user; (void)err; au_failed = 1; }
static void au_close(void) {
    if (au_stream) { AAudioStream_requestStop(au_stream); AAudioStream_close(au_stream); au_stream = 0; }
}
static void au_open(void) {
    au_close(); au_failed = 0;
    AAudioStreamBuilder *b = 0;
    if (AAudio_createStreamBuilder(&b) != AAUDIO_OK) { LOG("audio: createStreamBuilder failed"); return; }
    AAudioStreamBuilder_setDirection(b, AAUDIO_DIRECTION_OUTPUT);
    AAudioStreamBuilder_setPerformanceMode(b, AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
    AAudioStreamBuilder_setSharingMode(b, AAUDIO_SHARING_MODE_SHARED);
    AAudioStreamBuilder_setFormat(b, AAUDIO_FORMAT_PCM_I16);
    AAudioStreamBuilder_setChannelCount(b, 2);
    AAudioStreamBuilder_setSampleRate(b, 44100);
    AAudioStreamBuilder_setDataCallback(b, au_data, 0);
    AAudioStreamBuilder_setErrorCallback(b, au_error, 0);
    aaudio_result_t r = AAudioStreamBuilder_openStream(b, &au_stream);
    AAudioStreamBuilder_delete(b);
    if (r != AAUDIO_OK) { LOG("audio: openStream failed: %s", AAudio_convertResultToText(r)); au_stream = 0; return; }
    int32_t burst = AAudioStream_getFramesPerBurst(au_stream);
    AAudioStream_setBufferSizeInFrames(au_stream, burst * 2);
    r = AAudioStream_requestStart(au_stream);
    LOG("audio: stream %d Hz, %d ch, burst %d frames, buffer %d, start: %s", AAudioStream_getSampleRate(au_stream), AAudioStream_getChannelCount(au_stream),
        burst, AAudioStream_getBufferSizeInFrames(au_stream), AAudio_convertResultToText(r));
}

JNIEXPORT jint JNICALL Java_com_mxt_manxtt_MainActivity_nativeStart(JNIEnv *env, jobject o, jstring path) {
    const char *p = (*env)->GetStringUTFChars(env, path, 0);
    LOG("start %s", p);
    int rc = mxt_host_start(p);
    au_open();
    (*env)->ReleaseStringUTFChars(env, path, p);
    return rc;
}

/* returns the frame counter (0 = no picture yet); out[0]=w, out[1]=h, then w*h ARGB pixels */
JNIEXPORT jlong JNICALL Java_com_mxt_manxtt_MainActivity_nativeFrame(JNIEnv *env, jobject o, jintArray out) {
    static uint32_t buf[2 + 1024 * 768];
    if (au_failed) au_open();            /* headphones unplugged / device change: the stream was disconnected */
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

JNIEXPORT void JNICALL Java_com_mxt_manxtt_MainActivity_nativeJoy(JNIEnv *env, jobject o, jboolean on, jint x, jint y, jint z, jint buttons) {
    mxt_host_joy(on ? 1 : 0, x, y, z, (uint32_t)buttons);
}

JNIEXPORT void JNICALL Java_com_mxt_manxtt_MainActivity_nativeFpsCap(JNIEnv *env, jobject o, jint fps) {
    mxt_host_fps_cap(fps);
}

JNIEXPORT void JNICALL Java_com_mxt_manxtt_MainActivity_nativeStop(JNIEnv *env, jobject o) {
    mxt_host_stop();
}

JNIEXPORT void JNICALL Java_com_mxt_manxtt_MainActivity_nativeInfTime(JNIEnv *env, jobject o, jboolean on) {
    mxt_host_infinite_time(on ? 1 : 0);
}
