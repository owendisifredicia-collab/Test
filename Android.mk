LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := GangWarsOverhaul
LOCAL_SRC_FILES := gang_wars_overhaul.cpp mod/logger.cpp mod/config.cpp
LOCAL_C_INCLUDES := $(LOCAL_PATH)/include $(LOCAL_PATH)/include/mod $(LOCAL_PATH) $(LOCAL_PATH)/aml-psdk
LOCAL_CPPFLAGS += -std=c++17 -fexceptions -O2
LOCAL_LDLIBS += -llog
include $(BUILD_SHARED_LIBRARY)
