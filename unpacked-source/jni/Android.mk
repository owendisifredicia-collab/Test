LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)
LOCAL_MODULE := Jolt
LOCAL_SRC_FILES := ../external/libJolt.a
include $(PREBUILT_STATIC_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := GTA4Ragdoll
LOCAL_SRC_FILES := main.cpp
LOCAL_CPPFLAGS += -O2 -std=c++17 -fno-exceptions -fno-rtti -DNDEBUG
LOCAL_C_INCLUDES += $(LOCAL_PATH)/../include $(LOCAL_PATH)/../external/aml-psdk $(LOCAL_PATH)/../external
include $(LOCAL_PATH)/jolt-defines.mk
LOCAL_STATIC_LIBRARIES := Jolt
LOCAL_LDLIBS += -llog

include $(BUILD_SHARED_LIBRARY)
