LOCAL_PATH := $(call my-dir)
include $(CLEAR_VARS)
LOCAL_MODULE := EngineDebug
LOCAL_SRC_FILES := main.cpp mod/logger.cpp
LOCAL_C_INCLUDES := $(LOCAL_PATH)/include
LOCAL_CPPFLAGS += -std=c++17 -fexceptions
LOCAL_LDLIBS += -llog
include $(BUILD_SHARED_LIBRARY)

include $(CLEAR_VARS)
LOCAL_MODULE := LivingCity
LOCAL_SRC_FILES := living_city.cpp mod/logger.cpp
LOCAL_C_INCLUDES := $(LOCAL_PATH)/include $(LOCAL_PATH)
LOCAL_CPPFLAGS += -std=c++17 -fexceptions -O2
LOCAL_LDLIBS += -llog
include $(BUILD_SHARED_LIBRARY)
