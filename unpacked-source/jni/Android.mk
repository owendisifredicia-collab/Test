LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)

LOCAL_MODULE := GTA4Ragdoll
LOCAL_SRC_FILES := main.cpp
LOCAL_CPPFLAGS += -O2 -std=c++17 -fno-exceptions -fno-rtti -DNDEBUG
LOCAL_C_INCLUDES += $(LOCAL_PATH)/../include $(LOCAL_PATH)/../external/aml-psdk
LOCAL_LDLIBS += -llog

include $(BUILD_SHARED_LIBRARY)
