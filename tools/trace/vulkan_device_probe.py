#!/usr/bin/env python3
"""Probe whether a Vulkan physical device can actually be created.

Role: CI / local preflight for the SDL_GPU backend. ``sdlgpu_tests`` SKIPs
every GPU case when no device is available (so machines without a GPU can still
run the rest of the suite), which also means a green ctest run says nothing
about whether the GPU path was exercised. This probe never skips: with
``--require-device`` it exits non-zero unless at least one physical device is
enumerated, so a CI job fails loudly instead of silently skipping.

Lifecycle: long-lived; used by the Windows workflow's "Assert a Vulkan device
is available" step.
Platform: Windows / Linux / macOS; pure stdlib (ctypes), no SDK needed.
Needs: nothing beyond Python 3. Standard usage::

    python tools/trace/vulkan_device_probe.py --require-device
    python tools/trace/vulkan_device_probe.py --loader-dir <dir with vulkan-1.dll>

``--loader-dir`` loads a specific ``vulkan-1.dll`` / ``libvulkan.so.1`` instead of
whatever the system would resolve, which is how CI pins the bundled loader.
The exit code is 0 when the requested device conditions are met, 2 when
the library cannot be loaded, 3 when instance/device enumeration fails,
and 4 when the required device type or count does not match. Use
``--require-software`` to require that every enumerated device is a CPU ICD.
"""

import argparse
import ctypes
import os
import sys

VK_MAX_PHYSICAL_DEVICE_NAME_SIZE = 256
VK_MAX_DESCRIPTION_SIZE = 256

VK_STRUCTURE_TYPE_APPLICATION_INFO = 0
VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO = 1
VK_API_VERSION_1_0 = 1 << 22

VK_PHYSICAL_DEVICE_TYPE_CPU = 4

# VkPhysicalDeviceType starts at 0. These are the SDK enum values, so the label
# must not be shifted: a CPU device (4) printed as "virtual GPU" is exactly the
# kind of misreading that turns a software-Vulkan run into fake GPU evidence.
_DEVICE_TYPES = {
    0: "other",
    1: "integrated GPU",
    2: "discrete GPU",
    3: "virtual GPU",
    4: "CPU (software)",
}


class _AppInfo(ctypes.Structure):
    _fields_ = [
        ("sType", ctypes.c_int),
        ("pNext", ctypes.c_void_p),
        ("pApplicationName", ctypes.c_char_p),
        ("applicationVersion", ctypes.c_uint32),
        ("pEngineName", ctypes.c_char_p),
        ("engineVersion", ctypes.c_uint32),
        ("apiVersion", ctypes.c_uint32),
    ]


class _InstanceCreateInfo(ctypes.Structure):
    _fields_ = [
        ("sType", ctypes.c_int),
        ("pNext", ctypes.c_void_p),
        ("flags", ctypes.c_uint32),
        ("pApplicationInfo", ctypes.POINTER(_AppInfo)),
        ("enabledLayerCount", ctypes.c_uint32),
        ("ppEnabledLayerNames", ctypes.c_void_p),
        ("enabledExtensionCount", ctypes.c_uint32),
        ("ppEnabledExtensionNames", ctypes.c_void_p),
    ]


class _PhysicalDevicePropertiesPrefix(ctypes.Structure):
    _fields_ = [
        ("apiVersion", ctypes.c_uint32),
        ("driverVersion", ctypes.c_uint32),
        ("vendorID", ctypes.c_uint32),
        ("deviceID", ctypes.c_uint32),
        ("deviceType", ctypes.c_int),
        ("deviceName", ctypes.c_char * VK_MAX_PHYSICAL_DEVICE_NAME_SIZE),
        ("pipelineCacheUUID", ctypes.c_ubyte * 16),
    ]


class _PhysicalDeviceProperties(ctypes.Union):
    # Vulkan writes the entire fixed Vulkan 1.0 struct (824 bytes on x64),
    # including fields after pipelineCacheUUID. Reserve aligned storage for
    # the complete write and decode only the prefix used by the probe.
    _fields_ = [
        ("prefix", _PhysicalDevicePropertiesPrefix),
        ("storage", ctypes.c_uint64 * 128),
    ]


def _load_library(loader_dir):
    load = ctypes.WinDLL if os.name == "nt" else ctypes.CDLL
    if loader_dir:
        if os.name == "nt":
            name = os.path.join(loader_dir, "vulkan-1.dll")
        elif sys.platform == "darwin":
            name = os.path.join(loader_dir, "libvulkan.1.dylib")
        else:
            name = os.path.join(loader_dir, "libvulkan.so.1")
        return load(name), name
    if os.name == "nt":
        candidates = ("vulkan-1.dll",)
    elif sys.platform == "darwin":
        candidates = ("libvulkan.1.dylib", "libvulkan.dylib")
    else:
        candidates = ("libvulkan.so.1", "libvulkan.so")
    errors = []
    for cand in candidates:
        try:
            return load(cand), cand
        except OSError as exc:
            errors.append("%s: %s" % (cand, exc))
    raise OSError("cannot load the Vulkan loader: " + "; ".join(errors))


def enumerate_devices(loader_dir=None):
    """Return (library_name, [(device_type, type_name, device_name, api)]).

    Raises OSError when the loader cannot be loaded and RuntimeError when the
    Vulkan calls themselves fail.
    """
    lib, name = _load_library(loader_dir)
    # Set the argument types explicitly: the device handles come back from a
    # c_void_p array as plain ints, which ctypes cannot marshal on its own.
    lib.vkCreateInstance.argtypes = [
        ctypes.POINTER(_InstanceCreateInfo), ctypes.c_void_p,
        ctypes.POINTER(ctypes.c_void_p)]
    lib.vkCreateInstance.restype = ctypes.c_int
    lib.vkEnumeratePhysicalDevices.argtypes = [
        ctypes.c_void_p, ctypes.POINTER(ctypes.c_uint32),
        ctypes.POINTER(ctypes.c_void_p)]
    lib.vkEnumeratePhysicalDevices.restype = ctypes.c_int
    lib.vkGetPhysicalDeviceProperties.argtypes = [
        ctypes.c_void_p, ctypes.POINTER(_PhysicalDeviceProperties)]
    lib.vkGetPhysicalDeviceProperties.restype = None
    lib.vkDestroyInstance.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    lib.vkDestroyInstance.restype = None
    app = _AppInfo(
        VK_STRUCTURE_TYPE_APPLICATION_INFO,
        None,
        b"krkr2-vulkan-device-probe",
        0,
        b"none",
        0,
        VK_API_VERSION_1_0,
    )
    info = _InstanceCreateInfo(
        VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        None,
        0,
        ctypes.pointer(app),
        0,
        None,
        0,
        None,
    )
    instance = ctypes.c_void_p()
    rc = lib.vkCreateInstance(ctypes.pointer(info), None, ctypes.pointer(instance))
    if rc != 0:
        raise RuntimeError("vkCreateInstance failed: %d" % rc)
    try:
        count = ctypes.c_uint32(0)
        rc = lib.vkEnumeratePhysicalDevices(instance, ctypes.pointer(count), None)
        if rc != 0:
            raise RuntimeError(
                "vkEnumeratePhysicalDevices (count) failed: %d" % rc)
        devices = (ctypes.c_void_p * max(count.value, 1))()
        rc = lib.vkEnumeratePhysicalDevices(
            instance, ctypes.pointer(count), devices)
        if rc != 0:
            raise RuntimeError(
                "vkEnumeratePhysicalDevices failed: %d" % rc)
        found = []
        for index in range(count.value):
            storage = _PhysicalDeviceProperties()
            lib.vkGetPhysicalDeviceProperties(devices[index], ctypes.byref(storage))
            props = storage.prefix
            api = (props.apiVersion >> 22,
                   (props.apiVersion >> 12) & 0x3FF,
                   props.apiVersion & 0xFFF)
            type_name = _DEVICE_TYPES.get(props.deviceType, "unknown")
            found.append((props.deviceType, type_name,
                          props.deviceName.decode("utf-8", "replace"),
                          ".".join(str(part) for part in api)))
        return name, found
    finally:
        lib.vkDestroyInstance(instance, None)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument(
        "--require-device", action="store_true",
        help="exit non-zero when no physical device is enumerated")
    parser.add_argument(
        "--loader-dir", default=None,
        help="directory holding the Vulkan loader to load explicitly")
    device_type = parser.add_mutually_exclusive_group()
    device_type.add_argument(
        "--require-hardware", action="store_true",
        help="exit non-zero unless a non-CPU (hardware) device is enumerated")
    device_type.add_argument(
        "--require-software", action="store_true",
        help="exit non-zero unless all enumerated devices are CPU devices")
    args = parser.parse_args(argv)

    try:
        name, devices = enumerate_devices(args.loader_dir)
    except OSError as exc:
        print("vulkan_device_probe: LOADER_NOT_FOUND %s" % exc)
        return 2
    except RuntimeError as exc:
        print("vulkan_device_probe: VULKAN_ERROR %s" % exc)
        return 3

    if not devices:
        print("vulkan_device_probe: NO_DEVICE loader=%s" % name)
        return 4 if (args.require_device or args.require_hardware
                     or args.require_software) else 0

    for device_type, type_name, device_name, api in devices:
        print("vulkan_device_probe: device type=%d (%s) name=\"%s\" vulkan=%s"
              % (device_type, type_name, device_name, api))
    hardware = [d for d in devices if d[0] != VK_PHYSICAL_DEVICE_TYPE_CPU]
    if args.require_software and hardware:
        print("vulkan_device_probe: NON_SOFTWARE_DEVICE")
        return 4
    if args.require_hardware and not hardware:
        print("vulkan_device_probe: NO_HARDWARE_DEVICE (only software Vulkan)")
        return 4
    if not hardware:
        print("vulkan_device_probe: SOFTWARE_ONLY "
              "evidence level is correctness only, not performance or "
              "real-driver evidence")
    return 0


if __name__ == "__main__":
    sys.exit(main())