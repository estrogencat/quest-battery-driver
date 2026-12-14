#pragma once
// a steamvr interface that isn't in the public openvr_driver.h. its settings page can show live text
// from here. the layout matches openvr's c api (openvr_capi.h).

#include <openvr_driver.h>

namespace vr {

typedef uint64_t PathHandle_t;

struct PathWrite_t {
    PathHandle_t ulPath;
    EPropertyWriteType writeType;
    ETrackedPropertyError eSetError;
    void* pvBuffer;
    uint32_t unBufferSize;
    PropertyTypeTag_t unTag;
    ETrackedPropertyError eError;
    const char* pszPath;
};

struct PathRead_t;

class IVRPaths {
public:
    virtual ETrackedPropertyError ReadPathBatch(PropertyContainerHandle_t ulRootHandle, PathRead_t* pBatch, uint32_t unBatchEntryCount) = 0;
    virtual ETrackedPropertyError WritePathBatch(PropertyContainerHandle_t ulRootHandle, PathWrite_t* pBatch, uint32_t unBatchEntryCount) = 0;
    virtual ETrackedPropertyError StringToHandle(PathHandle_t* pHandle, const char* pchPath) = 0;
    virtual ETrackedPropertyError HandleToString(PathHandle_t pHandle, const char* pchBuffer, uint32_t unBufferSize, uint32_t* punBufferSizeUsed) = 0;
};

static const char* const IVRPaths_Version = "IVRPaths_001";

inline IVRPaths* VRPaths() {
    static IVRPaths* p = nullptr;
    if (!p) p = (IVRPaths*)VRDriverContext()->GetGenericInterface(IVRPaths_Version, nullptr);
    return p;
}

}  // namespace vr
