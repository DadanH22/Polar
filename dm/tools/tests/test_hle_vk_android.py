"""The Android direct-Vulkan front end must register every vk* import of Super Mario Galaxy's main
(build 9d08cadcbcc1cea428381745291f8bc2, read from the user's .nup), or that import still resolves to a named
unimplemented stub and the game stops before its first frame. No game files needed: the list is kept here with the test."""
import re
import unittest
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
SRC = REPO / 'dm/gfx/vk_android/hle_vk_android.c'

HagiImports = '''
vkGetInstanceProcAddr vkCreateInstance vkEnumeratePhysicalDevices vkGetPhysicalDeviceProperties vkGetPhysicalDeviceFeatures
vkGetPhysicalDeviceMemoryProperties vkGetPhysicalDeviceQueueFamilyProperties vkCreateDevice vkGetDeviceQueue vkCreateViSurfaceNN
vkGetPhysicalDeviceSurfaceSupportKHR vkGetPhysicalDeviceSurfaceCapabilitiesKHR vkGetPhysicalDeviceSurfaceFormatsKHR
vkGetPhysicalDeviceSurfacePresentModesKHR vkAllocateMemory vkFreeMemory vkMapMemory vkUnmapMemory vkFlushMappedMemoryRanges
vkInvalidateMappedMemoryRanges vkGetBufferMemoryRequirements vkGetImageMemoryRequirements vkGetImageMemoryRequirements2
vkGetImageSubresourceLayout vkCreateBuffer vkDestroyBuffer vkBindBufferMemory vkCreateImage vkDestroyImage vkBindImageMemory
vkCreateImageView vkDestroyImageView vkCreateSampler vkDestroySampler vkGetSwapchainImagesKHR vkCreateDescriptorSetLayout
vkDestroyDescriptorSetLayout vkCreateDescriptorPool vkDestroyDescriptorPool vkAllocateDescriptorSets vkFreeDescriptorSets
vkUpdateDescriptorSets vkCreatePipelineLayout vkDestroyPipelineLayout vkCreateShaderModule vkDestroyShaderModule
vkCreatePipelineCache vkDestroyPipelineCache vkGetPipelineCacheData vkMergePipelineCaches vkCreateGraphicsPipelines
vkDestroyPipeline vkCreateRenderPass vkDestroyRenderPass vkCreateFramebuffer vkDestroyFramebuffer vkCreateCommandPool
vkDestroyCommandPool vkAllocateCommandBuffers vkFreeCommandBuffers vkBeginCommandBuffer vkEndCommandBuffer vkResetCommandBuffer
vkCmdBeginRenderPass vkCmdEndRenderPass vkCmdBindPipeline vkCmdBindDescriptorSets vkCmdBindVertexBuffers vkCmdBindIndexBuffer
vkCmdSetViewport vkCmdSetScissor vkCmdDraw vkCmdDrawIndexed vkCmdPushConstants vkCmdPipelineBarrier vkCmdCopyImage
vkCmdCopyImageToBuffer vkQueueSubmit vkAcquireNextImageKHR vkQueuePresentKHR vkCreateFence vkDestroyFence vkResetFences
vkGetFenceStatus vkWaitForFences vkCreateSemaphore vkDestroySemaphore vkCreateSwapchainKHR vkDestroySwapchainKHR
vkCreateQueryPool vkDestroyQueryPool vkCmdBeginQuery vkCmdEndQuery vkCmdResetQueryPool vkCmdWriteTimestamp vkGetQueryPoolResults
'''.split()


class HleVkAndroid(unittest.TestCase):
    def test_every_hagi_import_is_registered(self):
        text = SRC.read_text(encoding='utf-8')
        have = set(re.findall(r'\bVK\(\s*(vk\w+)', text))
        missing = [name for name in HagiImports if name not in have]
        self.assertEqual(missing, [], 'the Android front end does not answer: ' + ', '.join(missing))

    def test_no_duplicate_registration(self):
        names = re.findall(r'\bVK\(\s*(vk\w+)', SRC.read_text(encoding='utf-8'))
        self.assertEqual(len(names), len(set(names)), 'a vk* name is registered twice in swhle')


if __name__ == '__main__': unittest.main()
