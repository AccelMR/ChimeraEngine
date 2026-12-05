/************************************************************************/
/**
 * @file chVulkanBindlessHeap.h
 * @author AccelMR
 * @date 2026/10/03
 * @brief
 * The descriptor heap every shader reads resources from.
 */
/************************************************************************/
#pragma once

#include "chVulkanPrerequisites.h"
#include "chSTDThreading.h"

namespace chEngineSDK {

/**
 * One descriptor set shared by every pipeline, laid out the way DXC compiles
 * ResourceDescriptorHeap (set 0, binding 0) and SamplerDescriptorHeap (set 0, binding 1).
 * Binding 0 is mutable, so one index space holds sampled images, storage images, uniform
 * and storage buffers, like a DX12 CBV/SRV/UAV heap. It also owns the single pipeline
 * layout (this set plus the push constants), which is why switching pipelines never
 * rebinds descriptors.
 */
class VulkanBindlessHeap
{
 public:
  VulkanBindlessHeap() = default;
  ~VulkanBindlessHeap();

  VulkanBindlessHeap(const VulkanBindlessHeap&) = delete;
  VulkanBindlessHeap&
  operator=(const VulkanBindlessHeap&) = delete;

  void
  initialize(VkDevice device);

  /**
   * Every index must have been freed and the device must be idle.
   */
  void
  destroy();

  NODISCARD uint32
  allocateResourceIndex();

  NODISCARD uint32
  allocateSamplerIndex();

  /**
   * Called by the deletion queue once no submitted work can read the index.
   */
  void
  freeResourceIndex(uint32 index);

  void
  freeSamplerIndex(uint32 index);

  void
  writeSampledImage(uint32 index, VkImageView view, VkImageLayout layout) const;

  /**
   * Shaders write it in the general layout (ResourceState::UnorderedAccess).
   */
  void
  writeStorageImage(uint32 index, VkImageView view) const;

  void
  writeUniformBuffer(uint32 index, VkBuffer buffer, VkDeviceSize size) const;

  void
  writeStorageBuffer(uint32 index, VkBuffer buffer, VkDeviceSize size) const;

  void
  writeSampler(uint32 index, VkSampler sampler) const;

  NODISCARD FORCEINLINE VkDescriptorSet
  getDescriptorSet() const
  {
    return m_descriptorSet;
  }

  NODISCARD FORCEINLINE VkPipelineLayout
  getPipelineLayout() const
  {
    return m_pipelineLayout;
  }

 private:
#if USING(CH_DEBUG_MODE)
  /**
   * Where a live index came from, so a leak or a double free names its owner.
   */
  struct IndexRecord
  {
    Array<uint64, 32> frames;
    VkDeviceSize bufferSize = 0;
    const ANSICHAR* kind = "not written";
    uint32 frameCount = 0;
    bool bLive = false;
  };
#endif

  /**
   * Index allocator: reuses freed indexes before growing.
   */
  struct IndexPool
  {
    Vector<uint32> freeIndexes;
    uint32 nextIndex = 0;
    uint32 capacity = 0;
#if USING(CH_DEBUG_MODE)
    // Debug data that the const write functions fill.
    mutable Vector<IndexRecord> records;
#endif
  };

  NODISCARD uint32
  allocate(IndexPool& pool, const ANSICHAR* poolName);

  void
  releaseIndex(IndexPool& pool, uint32 index, const ANSICHAR* poolName);

#if USING(CH_DEBUG_MODE)
  void
  recordWrite(const IndexPool& pool,
              uint32 index,
              const ANSICHAR* kind,
              VkDeviceSize size) const;

  /**
   * Logs every index still live with the call stack that asked for it. False when none is.
   */
  bool
  logLiveIndexes(const IndexPool& pool, const ANSICHAR* poolName) const;
#endif

  void
  writeImage(uint32 index, VkDescriptorType type, VkImageView view, VkImageLayout layout) const;

  void
  writeBuffer(uint32 index, VkDescriptorType type, VkBuffer buffer, VkDeviceSize size) const;

  VkDevice m_device = VK_NULL_HANDLE;
  VkDescriptorSetLayout m_setLayout = VK_NULL_HANDLE;
  VkDescriptorPool m_descriptorPool = VK_NULL_HANDLE;
  VkDescriptorSet m_descriptorSet = VK_NULL_HANDLE;
  VkPipelineLayout m_pipelineLayout = VK_NULL_HANDLE;

  IndexPool m_resourceIndexes;
  IndexPool m_samplerIndexes;
  mutable Mutex m_mutex;
};

} // namespace chEngineSDK
