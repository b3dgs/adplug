/*
 * Copyright (C) 2013-2026 Byron 3D Games Studio (www.b3dgs.com) Pierre-Alexandre (contact@b3dgs.com)
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program. If not, see <https://www.gnu.org/licenses/>.
 */

/*
 * JNI binding of adplug_decoder.h for the class com.b3dgs.adplug.AdPlug. The handle of a decoder is a
 * Java long; the Java class checks its arguments and that it is open before every call.
 */

#include "adplug_decoder.h"

#include <jni.h>

#include <stdlib.h>
#include <string.h>

#define ERROR_SIZE 256
#define CHUNK_FRAMES 1024

static void throw_java(JNIEnv * env, const char * type, const char * message)
{
    jclass cls = (*env)->FindClass(env, type);

    if (cls != NULL)
    {
        (*env)->ThrowNew(env, cls, message);
    }
}

static adplug_decoder_t * from(jlong handle)
{
    return (adplug_decoder_t *) (intptr_t) handle;
}

/* Releases the names and bytes taken from the Java arrays, the first count of them. */
static void release(JNIEnv * env, jobjectArray names, jobjectArray datas, const adplug_decoder_file_t * files,
                    int count)
{
    for (int i = 0; i < count; i++)
    {
        jstring name = (jstring) (*env)->GetObjectArrayElement(env, names, i);
        jbyteArray data = (jbyteArray) (*env)->GetObjectArrayElement(env, datas, i);

        if (files[i].name != NULL && name != NULL)
        {
            (*env)->ReleaseStringUTFChars(env, name, files[i].name);
        }
        if (files[i].data != NULL && data != NULL)
        {
            (*env)->ReleaseByteArrayElements(env, data, (jbyte *) files[i].data, JNI_ABORT); /* NOSONAR: the JNI API takes a non const pointer. */
        }
        (*env)->DeleteLocalRef(env, name);
        (*env)->DeleteLocalRef(env, data);
    }
}

JNIEXPORT jlong JNICALL Java_com_b3dgs_adplug_AdPlug_nativeOpen(JNIEnv * env, jclass cls, jobjectArray names,
                                                                jobjectArray datas, jint rate, jint emulator)
{
    char error[ERROR_SIZE];
    adplug_decoder_file_t files[ADPLUG_DECODER_MAX_FILES];
    adplug_decoder_t * decoder;
    jsize count;
    int taken = 0;

    (void) cls;
    count = (*env)->GetArrayLength(env, names);
    if (count < 1 || count > ADPLUG_DECODER_MAX_FILES || count != (*env)->GetArrayLength(env, datas))
    {
        throw_java(env, "java/lang/IllegalArgumentException", "1 to 16 files expected");
        return 0;
    }
    memset(files, 0, sizeof(files));
    for (int i = 0; i < count; i++)
    {
        jstring name = (jstring) (*env)->GetObjectArrayElement(env, names, i);
        jbyteArray data = (jbyteArray) (*env)->GetObjectArrayElement(env, datas, i);

        taken = i + 1;
        if (name == NULL || data == NULL)
        {
            (*env)->DeleteLocalRef(env, name);
            (*env)->DeleteLocalRef(env, data);
            release(env, names, datas, files, taken);
            throw_java(env, "java/lang/NullPointerException", "file name or data");
            return 0;
        }
        files[i].name = (*env)->GetStringUTFChars(env, name, NULL);
        files[i].size = (int) (*env)->GetArrayLength(env, data);
        files[i].data = (*env)->GetByteArrayElements(env, data, NULL);
        (*env)->DeleteLocalRef(env, name);
        (*env)->DeleteLocalRef(env, data);
        if (files[i].name == NULL || files[i].data == NULL)
        {
            /* An OutOfMemoryError is pending. */
            release(env, names, datas, files, taken);
            return 0;
        }
    }
    error[0] = '\0';
    decoder = adplug_decoder_open(files, (int) count, (int) rate, (int) emulator, error, ERROR_SIZE);
    release(env, names, datas, files, taken);
    if (decoder == NULL)
    {
        throw_java(env, "java/io/IOException", error);
        return 0;
    }
    return (jlong) (intptr_t) decoder;
}

JNIEXPORT jint JNICALL Java_com_b3dgs_adplug_AdPlug_nativeSubsongs(JNIEnv * env, jclass cls, jlong handle)
{
    (void) env;
    (void) cls;
    return adplug_decoder_subsongs(from(handle));
}

JNIEXPORT jint JNICALL Java_com_b3dgs_adplug_AdPlug_nativeRate(JNIEnv * env, jclass cls, jlong handle)
{
    (void) env;
    (void) cls;
    return adplug_decoder_rate(from(handle));
}

JNIEXPORT jint JNICALL Java_com_b3dgs_adplug_AdPlug_nativeEmulator(JNIEnv * env, jclass cls, jlong handle)
{
    (void) env;
    (void) cls;
    return adplug_decoder_emulator(from(handle));
}

JNIEXPORT jstring JNICALL Java_com_b3dgs_adplug_AdPlug_nativeFormat(JNIEnv * env, jclass cls, jlong handle)
{
    (void) cls;
    return (*env)->NewStringUTF(env, adplug_decoder_format(from(handle)));
}

JNIEXPORT void JNICALL Java_com_b3dgs_adplug_AdPlug_nativePlay(JNIEnv * env, jclass cls, jlong handle,
                                                               jint subsong)
{
    (void) cls;
    if (adplug_decoder_play(from(handle), (int) subsong) != 0)
    {
        throw_java(env, "java/io/IOException", adplug_decoder_error(from(handle)));
    }
}

JNIEXPORT jint JNICALL Java_com_b3dgs_adplug_AdPlug_nativeRead(JNIEnv * env, jclass cls, jlong handle,
                                                               jshortArray target, jint offset, jint frames)
{
    int16_t buffer[CHUNK_FRAMES * ADPLUG_DECODER_CHANNELS];
    jint done = 0;

    (void) cls;
    while (done < frames)
    {
        int wanted = frames - done < CHUNK_FRAMES ? frames - done : CHUNK_FRAMES;
        int read = adplug_decoder_read(from(handle), buffer, wanted);

        if (read < 0)
        {
            throw_java(env, "java/io/IOException", adplug_decoder_error(from(handle)));
            return -1;
        }
        if (read > 0)
        {
            (*env)->SetShortArrayRegion(env, target, offset + done * ADPLUG_DECODER_CHANNELS,
                                        read * ADPLUG_DECODER_CHANNELS, (const jshort *) buffer);
            done += read;
        }
        if (read < wanted)
        {
            break;
        }
    }
    return done;
}

JNIEXPORT jlong JNICALL Java_com_b3dgs_adplug_AdPlug_nativeFrames(JNIEnv * env, jclass cls, jlong handle,
                                                                  jint subsong)
{
    int64_t frames;

    (void) cls;
    frames = adplug_decoder_frames(from(handle), (int) subsong);
    if (frames < 0)
    {
        throw_java(env, "java/io/IOException", adplug_decoder_error(from(handle)));
        return -1;
    }
    return (jlong) frames;
}

JNIEXPORT void JNICALL Java_com_b3dgs_adplug_AdPlug_nativeClose(JNIEnv * env, jclass cls, jlong handle)
{
    (void) env;
    (void) cls;
    adplug_decoder_close(from(handle));
}

JNIEXPORT jstring JNICALL Java_com_b3dgs_adplug_AdPlug_nativeExtensions(JNIEnv * env, jclass cls)
{
    (void) cls;
    return (*env)->NewStringUTF(env, adplug_decoder_extensions());
}

JNIEXPORT jstring JNICALL Java_com_b3dgs_adplug_AdPlug_nativeVersion(JNIEnv * env, jclass cls)
{
    (void) cls;
    return (*env)->NewStringUTF(env, adplug_decoder_version());
}
