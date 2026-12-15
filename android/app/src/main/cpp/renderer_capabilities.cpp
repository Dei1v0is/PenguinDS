#include <jni.h>

#include <dlfcn.h>

#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

#include <vulkan/vulkan.h>

namespace {

class VulkanLibrary {
public:
    VulkanLibrary() : handle_(dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL)) {}

    ~VulkanLibrary() {
        if (handle_ != nullptr) {
            dlclose(handle_);
        }
    }

    template <typename Function>
    Function get(const char* name) const {
        return reinterpret_cast<Function>(dlsym(handle_, name));
    }

    bool isOpen() const {
        return handle_ != nullptr;
    }

private:
    void* handle_;
};

bool hasExtension(
    const std::vector<VkExtensionProperties>& extensions,
    const char* name) {
    for (const auto& extension : extensions) {
        if (std::string(extension.extensionName) == name) {
            return true;
        }
    }
    return false;
}

std::string probeVulkan() {
    VulkanLibrary library;
    if (!library.isOpen()) {
        return "Vulkan loader unavailable";
    }

    const auto getInstanceProcAddr =
        library.get<PFN_vkGetInstanceProcAddr>("vkGetInstanceProcAddr");
    if (getInstanceProcAddr == nullptr) {
        return "Vulkan loader has no vkGetInstanceProcAddr";
    }

    const auto enumerateInstanceExtensions =
        reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
            getInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceExtensionProperties"));
    const auto createInstance =
        reinterpret_cast<PFN_vkCreateInstance>(
            getInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance"));
    if (enumerateInstanceExtensions == nullptr || createInstance == nullptr) {
        return "Vulkan loader is missing instance entry points";
    }

    uint32_t instanceExtensionCount = 0;
    if (enumerateInstanceExtensions(nullptr, &instanceExtensionCount, nullptr) != VK_SUCCESS) {
        return "Vulkan instance extension enumeration failed";
    }
    std::vector<VkExtensionProperties> instanceExtensions(instanceExtensionCount);
    if (instanceExtensionCount > 0 &&
        enumerateInstanceExtensions(
            nullptr,
            &instanceExtensionCount,
            instanceExtensions.data()) != VK_SUCCESS) {
        return "Vulkan instance extension enumeration failed";
    }

    VkApplicationInfo applicationInfo{};
    applicationInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    applicationInfo.pApplicationName = "PenguinDS capability probe";
    applicationInfo.applicationVersion = 1;
    applicationInfo.pEngineName = "PenguinDS";
    applicationInfo.engineVersion = 1;
    applicationInfo.apiVersion = VK_API_VERSION_1_0;

    VkInstanceCreateInfo instanceCreateInfo{};
    instanceCreateInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    instanceCreateInfo.pApplicationInfo = &applicationInfo;

    VkInstance instance = VK_NULL_HANDLE;
    const VkResult createResult = createInstance(&instanceCreateInfo, nullptr, &instance);
    if (createResult != VK_SUCCESS) {
        return "vkCreateInstance failed with VkResult " + std::to_string(createResult);
    }

    const auto destroyInstance =
        reinterpret_cast<PFN_vkDestroyInstance>(
            getInstanceProcAddr(instance, "vkDestroyInstance"));
    const auto enumeratePhysicalDevices =
        reinterpret_cast<PFN_vkEnumeratePhysicalDevices>(
            getInstanceProcAddr(instance, "vkEnumeratePhysicalDevices"));
    const auto getPhysicalDeviceProperties =
        reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(
            getInstanceProcAddr(instance, "vkGetPhysicalDeviceProperties"));
    const auto enumerateDeviceExtensions =
        reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(
            getInstanceProcAddr(instance, "vkEnumerateDeviceExtensionProperties"));

    if (destroyInstance == nullptr ||
        enumeratePhysicalDevices == nullptr ||
        getPhysicalDeviceProperties == nullptr ||
        enumerateDeviceExtensions == nullptr) {
        if (destroyInstance != nullptr) {
            destroyInstance(instance, nullptr);
        }
        return "Vulkan instance is missing device query entry points";
    }

    uint32_t physicalDeviceCount = 0;
    VkResult result = enumeratePhysicalDevices(instance, &physicalDeviceCount, nullptr);
    if (result != VK_SUCCESS || physicalDeviceCount == 0) {
        destroyInstance(instance, nullptr);
        return "No Vulkan physical device found";
    }
    std::vector<VkPhysicalDevice> physicalDevices(physicalDeviceCount);
    result = enumeratePhysicalDevices(instance, &physicalDeviceCount, physicalDevices.data());
    if (result != VK_SUCCESS || physicalDeviceCount == 0) {
        destroyInstance(instance, nullptr);
        return "Vulkan physical device enumeration failed";
    }

    const VkPhysicalDevice physicalDevice = physicalDevices.front();
    VkPhysicalDeviceProperties properties{};
    getPhysicalDeviceProperties(physicalDevice, &properties);

    uint32_t deviceExtensionCount = 0;
    result = enumerateDeviceExtensions(physicalDevice, nullptr, &deviceExtensionCount, nullptr);
    if (result != VK_SUCCESS) {
        destroyInstance(instance, nullptr);
        return "Vulkan device extension enumeration failed";
    }
    std::vector<VkExtensionProperties> deviceExtensions(deviceExtensionCount);
    if (deviceExtensionCount > 0) {
        result = enumerateDeviceExtensions(
            physicalDevice,
            nullptr,
            &deviceExtensionCount,
            deviceExtensions.data());
        if (result != VK_SUCCESS) {
            destroyInstance(instance, nullptr);
            return "Vulkan device extension enumeration failed";
        }
    }
    destroyInstance(instance, nullptr);

    const bool timelineSemaphore =
        VK_VERSION_MAJOR(properties.apiVersion) > 1 ||
        (VK_VERSION_MAJOR(properties.apiVersion) == 1 &&
         VK_VERSION_MINOR(properties.apiVersion) >= 2) ||
        hasExtension(deviceExtensions, "VK_KHR_timeline_semaphore");

    std::ostringstream stream;
    stream << "Vulkan API "
           << VK_VERSION_MAJOR(properties.apiVersion) << '.'
           << VK_VERSION_MINOR(properties.apiVersion) << '.'
           << VK_VERSION_PATCH(properties.apiVersion)
           << "; GPU=" << properties.deviceName
           << "; driverVersion=0x" << std::hex << properties.driverVersion << std::dec
           << "; VK_KHR_surface="
           << (hasExtension(instanceExtensions, "VK_KHR_surface") ? "yes" : "no")
           << "; VK_KHR_android_surface="
           << (hasExtension(instanceExtensions, "VK_KHR_android_surface") ? "yes" : "no")
           << "; timelineSemaphore=" << (timelineSemaphore ? "yes" : "no");
    return stream.str();
}

}  // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_com_snods_emu_NativeBridge_queryVulkanCapabilities(JNIEnv* env, jobject) {
    const std::string result = probeVulkan();
    return env->NewStringUTF(result.c_str());
}
