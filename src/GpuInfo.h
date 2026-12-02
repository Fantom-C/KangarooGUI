// Device info helpers exported from the CUDA translation unit.
#ifndef KANGAROO_GPUINFO_H
#define KANGAROO_GPUINFO_H

#ifdef __cplusplus
extern "C" {
#endif

// Returns the number of CUDA devices (0 if the CUDA runtime is unavailable).
int kgpu_device_count();

// Fills name/sms/major/minor for the given device. Returns 0 on success.
int kgpu_device_info(int device, char* name, int nameLen, int* sms, int* major, int* minor);

#ifdef __cplusplus
}
#endif

#endif // KANGAROO_GPUINFO_H
