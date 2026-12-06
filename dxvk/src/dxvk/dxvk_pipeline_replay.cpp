#include <cstring>

#include <shader_cache_version.h>

#include "../util/util_env.h"

#include "dxvk_device.h"
#include "dxvk_pipeline_replay.h"
#include "dxvk_pipemanager.h"
#include "dxvk_shader_cache.h"

namespace dxvk {

  // File: a header (magic, the two state sizes, DXVK_SHADER_CACHE_VERSION), then records:
  // type, state size, shader keys, state bytes, and an FNV-1a checksum of all of those.
  static constexpr std::array<char, 8u> ReplayMagic = { 'D', 'X', 'V', 'K', 'R', 'P', 'L', '1' };

  struct ReplayRecordHeader {
    uint32_t type;
    uint32_t stateSize;
    uint64_t keys[5];
  };

  static_assert(sizeof(ReplayRecordHeader) == 48u);


  DxvkPipelineReplay::DxvkPipelineReplay(
          DxvkDevice*           device,
          DxvkPipelineManager*  manager,
          DxvkPipelineWorkers*  workers)
  : m_device(device), m_manager(manager), m_workers(workers) {
    if (!isEnabled(device))
      return;

    auto paths = DxvkShaderCache::getDefaultFilePaths();

    if (paths.directory.empty() || paths.binFile.empty())
      return;

    // <hash>.dxvk.bin -> <hash>.dxvk.replay
    std::string base = paths.binFile.substr(0u, paths.binFile.size() - 4u);
    m_filePath = paths.directory + env::PlatformDirSlash + base + ".replay";
    m_inflightPath = m_filePath + "-inflight";

    if (!openFile(paths.directory))
      return;

    m_enabled = true;
    m_writer = dxvk::thread([this] { runWriter(); });
  }


  DxvkPipelineReplay::~DxvkPipelineReplay() {
    if (m_writer.joinable()) {
      { std::unique_lock lock(m_writeMutex);
        m_stopWriter = true;
        m_writeCond.notify_one();
      }

      m_writer.join();
    }

    if (m_enabled) {
      Logger::info(str::format("Pipeline replay: built ", m_built.load(), " of ", m_dispatched.load(),
        " dispatched from ", m_entries.size(), " recorded; ", m_onDemand.load(), " built at their draw or dispatch"));
    }
  }


  void DxvkPipelineReplay::registerShader(
    const Rc<DxvkShader>&                 shader) {
    if (!m_enabled || shader == nullptr)
      return;

    uint64_t key = getShaderKey(shader.ptr());

    std::lock_guard lock(m_mutex);
    m_shaderKeys.insert_or_assign(shader.ptr(), key);

    if (m_ambiguousKeys.count(key))
      return;

    auto existing = m_shadersByKey.find(key);

    if (existing != m_shadersByKey.end()) {
      // Two shaders by one name (variants of one shader): its pipelines
      // can't tell which they were made with, so leave them out.
      if (existing->second != shader) {
        m_ambiguousKeys.insert(key);
        m_shadersByKey.erase(existing);
      }

      return;
    }

    m_shadersByKey.emplace(key, shader);

    auto range = m_entriesByShader.equal_range(key);

    for (auto i = range.first; i != range.second; i++) {
      Entry& entry = m_entries[i->second];

      if (entry.missing && !(--entry.missing))
        dispatchLocked(i->second);
    }
  }


  void DxvkPipelineReplay::recordGraphics(
    const DxvkGraphicsPipelineShaders&    shaders,
    const DxvkGraphicsPipelineStateInfo&  state) {
    if (!m_enabled)
      return;

    std::array<DxvkShader*, MaxShaders> list = {
      shaders.vs.ptr(), shaders.tcs.ptr(), shaders.tes.ptr(), shaders.gs.ptr(), shaders.fs.ptr() };
    std::array<uint64_t, MaxShaders> keys = { };

    { std::lock_guard lock(m_mutex);

      for (uint32_t i = 0u; i < MaxShaders; i++) {
        if (!list[i])
          continue;

        auto key = m_shaderKeys.find(list[i]);

        // Pipelines of shaders the application didn't create (DXVK's own) aren't recorded
        if (key == m_shaderKeys.end() || m_ambiguousKeys.count(key->second))
          return;

        keys[i] = key->second;
      }
    }

    addRecord(EntryType::Graphics, keys, &state, sizeof(state));
  }


  void DxvkPipelineReplay::recordCompute(
    const DxvkComputePipelineShaders&     shaders,
    const DxvkComputePipelineStateInfo&   state) {
    if (!m_enabled || shaders.cs == nullptr)
      return;

    std::array<uint64_t, MaxShaders> keys = { };

    { std::lock_guard lock(m_mutex);
      auto key = m_shaderKeys.find(shaders.cs.ptr());

      if (key == m_shaderKeys.end() || m_ambiguousKeys.count(key->second))
        return;

      keys[0] = key->second;
    }

    addRecord(EntryType::Compute, keys, &state, sizeof(state));
  }


  void DxvkPipelineReplay::compileEntry(
          uint32_t                        index) {
    Entry entry;
    std::array<Rc<DxvkShader>, MaxShaders> shaders;

    { std::lock_guard lock(m_mutex);
      entry = m_entries[index];

      for (uint32_t i = 0u; i < MaxShaders; i++) {
        if (!entry.keys[i])
          continue;

        auto shader = m_shadersByKey.find(entry.keys[i]);

        if (shader == m_shadersByKey.end())
          return;   // became ambiguous since

        shaders[i] = shader->second;
      }

    }

    { std::lock_guard lock(m_inflightMutex);
      m_inflight.insert(entry.checksum);
      writeInflightLocked();
    }

    if (entry.type == EntryType::Graphics) {
      DxvkGraphicsPipelineShaders set;
      set.vs  = shaders[0];
      set.tcs = shaders[1];
      set.tes = shaders[2];
      set.gs  = shaders[3];
      set.fs  = shaders[4];

      DxvkGraphicsPipeline* pipeline = set.vs != nullptr
        ? m_manager->createGraphicsPipeline(set) : nullptr;

      if (pipeline) {
        pipeline->acquirePipeline();
        pipeline->compilePipeline(entry.gfxState);
        pipeline->releasePipeline();
      }
    } else {
      DxvkComputePipelineShaders set;
      set.cs = shaders[0];

      DxvkComputePipeline* pipeline = m_manager->createComputePipeline(set);

      if (pipeline)
        pipeline->compilePipeline(entry.csState);
    }

    m_built += 1u;

    std::lock_guard lock(m_inflightMutex);
    m_inflight.erase(entry.checksum);
    writeInflightLocked();
  }


  bool DxvkPipelineReplay::isEnabled(DxvkDevice* device) {
    if (env::getEnvVar("DXVK_PIPELINE_REPLAY") == "0")
      return false;

    if (env::getEnvVar("DXVK_SHADER_CACHE") == "0" || !DxvkShader::getShaderDumpPath().empty())
      return false;

    Tristate option = device->config().pipelineReplay;

    if (option == Tristate::False)
      return false;

    // Pipeline libraries already build most pipelines ahead of their draws
    return option == Tristate::True || !device->canUseGraphicsPipelineLibrary();
  }


  uint64_t DxvkPipelineReplay::getShaderKey(DxvkShader* shader) {
    std::string name = shader->debugName();
    uint64_t key = bit::fnv1a_hash(name.data(), name.size());
    return key ? key : 1u;   // 0 marks an absent stage
  }


  bool DxvkPipelineReplay::openFile(const std::string& directory) {
    std::unordered_set<uint64_t> dropped = readInflight();

    if (!dropped.empty()) {
      std::lock_guard lock(m_inflightMutex);
      writeInflightLocked();   // read once: empty it
    }

    m_file = util::File(m_filePath, util::FileFlags(
      util::FileFlag::AllowRead, util::FileFlag::AllowWrite, util::FileFlag::Exclusive));

    if (m_file) {
      loadEntries(dropped);
      return bool(m_file);
    }

    // No file yet: start one
    auto flags = util::FileFlags(util::FileFlag::AllowRead,
      util::FileFlag::AllowWrite, util::FileFlag::Truncate, util::FileFlag::Exclusive);
    m_file = util::File(m_filePath, flags);

    if (!m_file) {
      env::createDirectory(directory);
      m_file = util::File(m_filePath, flags);
    }

    if (!m_file) {
      Logger::warn(str::format("Pipeline replay: can't open ", m_filePath));
      return false;
    }

    std::vector<uint8_t> header(ReplayMagic.begin(), ReplayMagic.end());
    uint32_t sizes[3] = { uint32_t(sizeof(DxvkGraphicsPipelineStateInfo)),
      uint32_t(sizeof(DxvkComputePipelineStateInfo)), uint32_t(std::strlen(DXVK_SHADER_CACHE_VERSION)) };
    header.insert(header.end(), reinterpret_cast<uint8_t*>(sizes), reinterpret_cast<uint8_t*>(sizes) + sizeof(sizes));
    header.insert(header.end(), DXVK_SHADER_CACHE_VERSION, DXVK_SHADER_CACHE_VERSION + sizes[2]);
    return m_file.append(header.size(), header.data()) && m_file.flush();
  }


  void DxvkPipelineReplay::loadEntries(const std::unordered_set<uint64_t>& dropped) {
    size_t size = m_file.size();
    std::vector<uint8_t> data(size);

    if (size && !m_file.read(0u, size, data.data()))
      data.clear();

    // Header
    size_t offset = ReplayMagic.size() + 3u * sizeof(uint32_t);
    bool valid = data.size() >= offset && !std::memcmp(data.data(), ReplayMagic.data(), ReplayMagic.size());
    uint32_t sizes[3] = { };

    if (valid) {
      std::memcpy(sizes, &data[ReplayMagic.size()], sizeof(sizes));
      valid = sizes[0] == sizeof(DxvkGraphicsPipelineStateInfo)
           && sizes[1] == sizeof(DxvkComputePipelineStateInfo)
           && sizes[2] == std::strlen(DXVK_SHADER_CACHE_VERSION)
           && data.size() >= offset + sizes[2]
           && !std::memcmp(&data[offset], DXVK_SHADER_CACHE_VERSION, sizes[2]);
      offset += sizes[2];
    }

    std::vector<std::vector<uint8_t>> kept;
    bool rewrite = !valid;

    while (valid && offset < data.size()) {
      ReplayRecordHeader rh;

      if (data.size() - offset < sizeof(rh)) {
        rewrite = true;
        break;
      }

      std::memcpy(&rh, &data[offset], sizeof(rh));

      size_t stateSize = rh.type == uint32_t(EntryType::Graphics) ? sizeof(DxvkGraphicsPipelineStateInfo)
                       : rh.type == uint32_t(EntryType::Compute)  ? sizeof(DxvkComputePipelineStateInfo) : 0u;
      size_t recordSize = sizeof(rh) + stateSize + sizeof(uint64_t);

      if (!stateSize || rh.stateSize != stateSize || data.size() - offset < recordSize) {
        rewrite = true;   // damaged or cut short: keep what came before
        break;
      }

      uint64_t checksum;
      std::memcpy(&checksum, &data[offset + recordSize - sizeof(checksum)], sizeof(checksum));

      if (checksum != bit::fnv1a_hash(&data[offset], recordSize - sizeof(checksum))) {
        rewrite = true;
        break;
      }

      if (dropped.count(checksum) || m_known.count(checksum) || m_entries.size() >= MaxEntries) {
        rewrite = true;
      } else {
        Entry entry;
        entry.type = EntryType(rh.type);
        entry.checksum = checksum;

        for (uint32_t i = 0u; i < MaxShaders; i++)
          entry.keys[i] = rh.keys[i];

        if (entry.type == EntryType::Graphics)
          std::memcpy(static_cast<void*>(&entry.gfxState), &data[offset + sizeof(rh)], stateSize);
        else
          std::memcpy(static_cast<void*>(&entry.csState), &data[offset + sizeof(rh)], stateSize);

        uint32_t index = uint32_t(m_entries.size());

        for (uint32_t i = 0u; i < MaxShaders; i++) {
          if (entry.keys[i]) {
            entry.missing += 1u;
            m_entriesByShader.emplace(entry.keys[i], index);
          }
        }

        m_known.insert(checksum);
        m_entries.push_back(entry);
        kept.emplace_back(data.begin() + offset, data.begin() + offset + recordSize);
      }

      offset += recordSize;
    }

    if (dropped.size()) {
      Logger::warn(str::format("Pipeline replay: the last launch ended while building ",
        dropped.size(), " recorded pipelines; leaving them out"));
    }

    if (rewrite) {
      // Write the file again with only the records kept
      m_file = util::File();
      m_file = util::File(m_filePath, util::FileFlags(util::FileFlag::AllowRead,
        util::FileFlag::AllowWrite, util::FileFlag::Truncate, util::FileFlag::Exclusive));

      if (!m_file)
        return;

      std::vector<uint8_t> header(ReplayMagic.begin(), ReplayMagic.end());
      uint32_t newSizes[3] = { uint32_t(sizeof(DxvkGraphicsPipelineStateInfo)),
        uint32_t(sizeof(DxvkComputePipelineStateInfo)), uint32_t(std::strlen(DXVK_SHADER_CACHE_VERSION)) };
      header.insert(header.end(), reinterpret_cast<uint8_t*>(newSizes), reinterpret_cast<uint8_t*>(newSizes) + sizeof(newSizes));
      header.insert(header.end(), DXVK_SHADER_CACHE_VERSION, DXVK_SHADER_CACHE_VERSION + newSizes[2]);

      bool ok = m_file.append(header.size(), header.data());

      for (const auto& record : kept)
        ok = ok && m_file.append(record.size(), record.data());

      if (!ok || !m_file.flush()) {
        Logger::warn(str::format("Pipeline replay: can't write ", m_filePath));
        m_file = util::File();
        return;
      }
    }

    Logger::info(str::format("Pipeline replay: ", m_entries.size(), " recorded pipelines in ", m_filePath));
  }


  std::unordered_set<uint64_t> DxvkPipelineReplay::readInflight() {
    std::unordered_set<uint64_t> result;

    util::File file(m_inflightPath, util::FileFlags(util::FileFlag::AllowRead));

    if (!file)
      return result;

    size_t size = file.size();
    std::vector<uint64_t> checksums(size / sizeof(uint64_t));

    if (checksums.size() && file.read(0u, checksums.size() * sizeof(uint64_t), checksums.data())) {
      for (uint64_t c : checksums)
        result.insert(c);
    }

    return result;
  }


  void DxvkPipelineReplay::writeInflightLocked() {
    std::vector<uint64_t> checksums(m_inflight.begin(), m_inflight.end());

    util::File file(m_inflightPath, util::FileFlags(
      util::FileFlag::AllowWrite, util::FileFlag::Truncate));

    if (file && checksums.size())
      file.write(0u, checksums.size() * sizeof(uint64_t), checksums.data());
  }


  void DxvkPipelineReplay::addRecord(
          EntryType                       type,
    const std::array<uint64_t, MaxShaders>& keys,
    const void*                           state,
          size_t                          stateSize) {
    m_onDemand += 1u;

    std::vector<uint8_t> record = serialize(type, keys, state, stateSize);

    uint64_t checksum;
    std::memcpy(&checksum, &record[record.size() - sizeof(checksum)], sizeof(checksum));

    { std::lock_guard lock(m_mutex);

      if (m_known.size() >= MaxEntries || !m_known.insert(checksum).second)
        return;
    }

    std::lock_guard lock(m_writeMutex);
    m_writeQueue.push_back(std::move(record));
    m_writeCond.notify_one();
  }


  void DxvkPipelineReplay::dispatchLocked(
          uint32_t                        index) {
    Entry& entry = m_entries[index];

    if (std::exchange(entry.dispatched, true))
      return;

    m_dispatched += 1u;
    m_workers->compileReplayEntry(this, index, DxvkPipelinePriority::Low);
  }


  std::vector<uint8_t> DxvkPipelineReplay::serialize(
          EntryType                       type,
    const std::array<uint64_t, MaxShaders>& keys,
    const void*                           state,
          size_t                          stateSize) {
    ReplayRecordHeader rh = { };
    rh.type = uint32_t(type);
    rh.stateSize = uint32_t(stateSize);

    for (uint32_t i = 0u; i < MaxShaders; i++)
      rh.keys[i] = keys[i];

    std::vector<uint8_t> record(sizeof(rh) + stateSize + sizeof(uint64_t));
    std::memcpy(record.data(), &rh, sizeof(rh));
    std::memcpy(record.data() + sizeof(rh), state, stateSize);

    uint64_t checksum = bit::fnv1a_hash(record.data(), sizeof(rh) + stateSize);
    std::memcpy(record.data() + sizeof(rh) + stateSize, &checksum, sizeof(checksum));
    return record;
  }


  void DxvkPipelineReplay::runWriter() {
    env::setThreadName("dxvk-replay");

    while (true) {
      std::vector<std::vector<uint8_t>> records;
      bool stop;

      { std::unique_lock lock(m_writeMutex);
        m_writeCond.wait(lock, [this] { return m_stopWriter || !m_writeQueue.empty(); });
        records = std::move(m_writeQueue);
        m_writeQueue.clear();
        stop = m_stopWriter;
      }

      if (m_file && records.size()) {
        bool ok = true;

        for (const auto& record : records)
          ok = ok && m_file.append(record.size(), record.data());

        if (!ok || !m_file.flush()) {
          Logger::warn(str::format("Pipeline replay: can't write ", m_filePath, ", recording stops"));
          m_file = util::File();
        }
      }

      if (stop)
        return;
    }
  }

}
