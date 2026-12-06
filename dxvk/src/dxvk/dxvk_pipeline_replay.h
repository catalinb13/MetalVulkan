#pragma once

#include <atomic>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../util/thread.h"
#include "../util/util_file.h"

#include "dxvk_graphics_state.h"
#include "dxvk_shader.h"

namespace dxvk {

  class DxvkDevice;
  class DxvkPipelineManager;
  class DxvkPipelineWorkers;
  struct DxvkGraphicsPipelineShaders;
  struct DxvkComputePipelineShaders;

  /**
   * \brief Pipeline replay
   *
   * MetalSharp: without graphics pipeline libraries (MoltenVK), DXVK builds a pipeline
   * for each shader set and state at its first draw or dispatch, on the CS thread. This
   * records each one's shaders (by name) and state in <exe>.dxvk.replay next to the shader
   * cache, and on a later launch builds those pipelines on the low-priority compiler
   * threads as soon as the game has created all of their shaders, so that the draw finds
   * them built.
   *
   * While a recorded pipeline builds, its checksum is listed in <exe>.dxvk.replay-inflight;
   * a launch that finds that file left over drops the pipelines it lists, in case one of
   * them is what ended it.
   *
   * DXVK_PIPELINE_REPLAY=0 or dxvk.pipelineReplay = False turns it off. It is also off with
   * graphics pipeline libraries, and with DXVK_SHADER_CACHE=0.
   */
  class DxvkPipelineReplay {

  public:

    DxvkPipelineReplay(
            DxvkDevice*           device,
            DxvkPipelineManager*  manager,
            DxvkPipelineWorkers*  workers);

    ~DxvkPipelineReplay();

    /**
     * \brief Notes a shader the application created
     *
     * Dispatches the recorded pipelines whose shaders all exist now.
     */
    void registerShader(
      const Rc<DxvkShader>&                 shader);

    /**
     * \brief Records a graphics pipeline built on demand
     */
    void recordGraphics(
      const DxvkGraphicsPipelineShaders&    shaders,
      const DxvkGraphicsPipelineStateInfo&  state);

    /**
     * \brief Records a compute pipeline built on demand
     */
    void recordCompute(
      const DxvkComputePipelineShaders&     shaders,
      const DxvkComputePipelineStateInfo&   state);

    /**
     * \brief Builds a recorded pipeline (on a compiler thread)
     */
    void compileEntry(
            uint32_t                        index);

  private:

    static constexpr uint32_t MaxShaders = 5u;
    static constexpr uint32_t MaxEntries = 1u << 17;

    enum class EntryType : uint32_t {
      Graphics = 1u,
      Compute  = 2u,
    };

    struct Entry {
      EntryType                     type = EntryType::Graphics;
      std::array<uint64_t, MaxShaders> keys = { };
      DxvkGraphicsPipelineStateInfo gfxState;
      DxvkComputePipelineStateInfo  csState;
      uint64_t                      checksum = 0u;
      uint32_t                      missing = 0u;
      bool                          dispatched = false;
    };

    DxvkDevice*                     m_device;
    DxvkPipelineManager*            m_manager;
    DxvkPipelineWorkers*            m_workers;

    bool                            m_enabled = false;

    std::string                     m_filePath;
    std::string                     m_inflightPath;

    dxvk::mutex                     m_mutex;

    std::vector<Entry>              m_entries;
    std::unordered_multimap<uint64_t, uint32_t> m_entriesByShader;
    std::unordered_set<uint64_t>    m_known;

    std::unordered_map<const DxvkShader*, uint64_t> m_shaderKeys;
    std::unordered_map<uint64_t, Rc<DxvkShader>>    m_shadersByKey;
    std::unordered_set<uint64_t>    m_ambiguousKeys;

    dxvk::mutex                     m_inflightMutex;
    std::unordered_set<uint64_t>    m_inflight;
    std::atomic<uint32_t>           m_dispatched = { 0u };
    std::atomic<uint32_t>           m_built = { 0u };
    std::atomic<uint32_t>           m_onDemand = { 0u };

    dxvk::mutex                     m_writeMutex;
    dxvk::condition_variable        m_writeCond;
    std::vector<std::vector<uint8_t>> m_writeQueue;
    bool                            m_stopWriter = false;
    dxvk::thread                    m_writer;
    util::File                      m_file;

    static bool isEnabled(DxvkDevice* device);

    static uint64_t getShaderKey(DxvkShader* shader);

    bool openFile(const std::string& directory);

    void loadEntries(const std::unordered_set<uint64_t>& dropped);

    std::unordered_set<uint64_t> readInflight();

    void writeInflightLocked();

    void addRecord(
            EntryType                       type,
      const std::array<uint64_t, MaxShaders>& keys,
      const void*                           state,
            size_t                          stateSize);

    void dispatchLocked(
            uint32_t                        index);

    static std::vector<uint8_t> serialize(
            EntryType                       type,
      const std::array<uint64_t, MaxShaders>& keys,
      const void*                           state,
            size_t                          stateSize);

    void runWriter();

  };

}
