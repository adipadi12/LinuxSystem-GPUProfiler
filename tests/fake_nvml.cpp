#include <nvml.h>

struct nvmlDevice_st {
    unsigned index;
};

extern "C" {

nvmlReturn_t nvmlInit_v2() { return NVML_SUCCESS; }
nvmlReturn_t nvmlShutdown() { return NVML_SUCCESS; }

nvmlReturn_t nvmlDeviceGetCount_v2(unsigned* count) {
    *count = 2;
    return NVML_SUCCESS;
}

nvmlReturn_t nvmlDeviceGetHandleByIndex_v2(unsigned index, nvmlDevice_t* handle) {
    static nvmlDevice_st devices[]{{0}, {1}};
    if (index >= 2) {
        return NVML_ERROR_INVALID_ARGUMENT;
    }
    *handle = &devices[index];
    return NVML_SUCCESS;
}

nvmlReturn_t nvmlDeviceGetMemoryInfo_v2(nvmlDevice_t device, nvmlMemory_v2_t* memory) {
    if (memory->version != nvmlMemory_v2) {
        return NVML_ERROR_INVALID_ARGUMENT;
    }
    if (device->index == 1) {
        return NVML_ERROR_NOT_SUPPORTED;
    }
    *memory = {nvmlMemory_v2, 1024, 128, 512, 384};
    return NVML_SUCCESS;
}

nvmlReturn_t nvmlDeviceGetMemoryInfo(nvmlDevice_t, nvmlMemory_t* memory) {
    *memory = {1024, 512, 512};
    return NVML_SUCCESS;
}

nvmlReturn_t nvmlDeviceGetGraphicsRunningProcesses_v3(nvmlDevice_t, unsigned* count, nvmlProcessInfo_t* rows) {
    if (!rows || *count < 1) {
        *count = 1;
        return NVML_ERROR_INSUFFICIENT_SIZE;
    }
    rows[0] = {};
    rows[0].pid = 41;
    rows[0].usedGpuMemory = 128;
    *count = 1;
    return NVML_SUCCESS;
}

} // extern "C"
