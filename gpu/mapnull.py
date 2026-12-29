# In WSL: python3 mapnull.py [dxvk/src]. When no memory is left DXVK used an empty result as if it were a buffer (CS2, 2026-12-29).
# Now: small mapped blocks come from the kernel driver's reserve (1 MB at a time); if that fails too, wait for the chip and write into the memory in use.
import os,sys
R=sys.argv[1] if len(sys.argv)>1 else os.path.expanduser('~/wintc/nxd3d/thirdparty/dxvk/src')
def ed(f,prs):
    p=R+'/'+f; s=open(p).read()
    if 'memory is full' in s or 'memory can be full' in s: print('already',f); return
    for a,b in prs:
        assert s.count(a)==1,(f,s.count(a),a); s=s.replace(a,b)
    open(p,'w').write(s); print('done',f)
ed('dxvk/dxvk_memory.cpp',[("""      desiredSize /= 2u;
    }

    if (!chunk.memory)
      return false;
""","""      desiredSize /= 2u;
    }

    // nx: memory is full. The kernel driver keeps a reserve for blocks of up to 1 MB
    constexpr VkDeviceSize SmallChunk = 1ull << 20;

    if (!chunk.memory && requiredSize <= SmallChunk && (properties & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT))
      chunk = allocateDeviceMemory(type, SmallChunk, nullptr);

    if (!chunk.memory)
      return false;
""")])
ed('d3d11/d3d11_buffer.h',[("""      m_mapPtr = allocation->mapPtr();
      return allocation;""","""      if (likely(allocation))   // nx: memory can be full, then the caller goes on with what it has
        m_mapPtr = allocation->mapPtr();
      return allocation;""")])
ed('d3d11/d3d11_texture.h',[("""buffer->allocateStorage();
        m_buffers[Subresource].slice = slice;""","""buffer->allocateStorage();
        if (likely(slice))      // nx: memory can be full, then the caller goes on with what it has
          m_buffers[Subresource].slice = slice;"""),
("""      m_mapPtr = storage->mapPtr();
      return storage;""","""      if (likely(storage))
        m_mapPtr = storage->mapPtr();
      return storage;""")])
ed('d3d11/d3d11_context_imm.cpp',[("""      auto bufferSlice = pResource->DiscardSlice(&m_allocationCache);
      pMappedResource->pData      = bufferSlice->mapPtr();
""","""      auto bufferSlice = pResource->DiscardSlice(&m_allocationCache);

      // nx: memory is full: wait for the chip and use the buffer's present memory
      if (unlikely(!bufferSlice)) {
        WaitForResource(*pResource->GetBuffer(), pResource->GetSequenceNumber(), D3D11_MAP_WRITE, 0u);
        pMappedResource->pData      = pResource->GetMapPtr();
        pMappedResource->RowPitch   = bufferSize;
        pMappedResource->DepthPitch = bufferSize;
        return S_OK;
      }

      pMappedResource->pData      = bufferSlice->mapPtr();
"""),
("""      if (doInvalidatePreserve) {
        auto srcPtr = pResource->GetMapPtr();

        auto dstSlice = pResource->DiscardSlice(nullptr);
        auto dstPtr""","""      auto srcPtr = pResource->GetMapPtr();
      Rc<DxvkResourceAllocation> dstSlice;

      if (doInvalidatePreserve)
        dstSlice = pResource->DiscardSlice(nullptr);

      if (dstSlice) {
        auto dstPtr"""),
("""      if (MapType == D3D11_MAP_WRITE_DISCARD) {
        EmitCs([
          cImage = std::move(mappedImage),
          cStorage = pResource->DiscardStorage()
        ]""","""      Rc<DxvkResourceAllocation> newStorage;

      if (MapType == D3D11_MAP_WRITE_DISCARD)
        newStorage = pResource->DiscardStorage();

      if (newStorage) {
        EmitCs([
          cImage = std::move(mappedImage),
          cStorage = std::move(newStorage)
        ]"""),
("""      if (doFlags & DoInvalidate) {
        VkDeviceSize bufferSize = mappedBuffer->info().size;

        auto srcSlice = pResource->GetMappedSlice(Subresource);
        auto dstSlice = pResource->DiscardSlice(Subresource);
""","""      Rc<DxvkResourceAllocation> srcSlice, dstSlice;

      if (doFlags & DoInvalidate) {
        srcSlice = pResource->GetMappedSlice(Subresource);
        dstSlice = pResource->DiscardSlice(Subresource);

        if (unlikely(!dstSlice)) {
          doFlags = DoWait;
          MapFlags &= ~D3D11_MAP_FLAG_DO_NOT_WAIT;
        }
      }

      if (doFlags & DoInvalidate) {
        VkDeviceSize bufferSize = mappedBuffer->info().size;
"""),
("""      auto bufferSlice = pDstBuffer->DiscardSlice(&m_allocationCache);
      mapPtr = bufferSlice->mapPtr();

      EmitCs([
        cBuffer      = pDstBuffer->GetBuffer(),
        cBufferSlice = std::move(bufferSlice)
      ] (DxvkContext* ctx) mutable {
        ctx->invalidateBuffer(cBuffer, std::move(cBufferSlice));
      });
""","""      auto bufferSlice = pDstBuffer->DiscardSlice(&m_allocationCache);

      if (unlikely(!bufferSlice)) {
        WaitForResource(*pDstBuffer->GetBuffer(), pDstBuffer->GetSequenceNumber(), D3D11_MAP_WRITE, 0u);
        mapPtr = pDstBuffer->GetMapPtr();
      } else {
        mapPtr = bufferSlice->mapPtr();

        EmitCs([
          cBuffer      = pDstBuffer->GetBuffer(),
          cBufferSlice = std::move(bufferSlice)
        ] (DxvkContext* ctx) mutable {
          ctx->invalidateBuffer(cBuffer, std::move(cBufferSlice));
        });
      }
""")])
ed('dxvk/dxvk_context.cpp',[("""    this->invalidateBuffer(buffer, buffer->allocateStorage());
    return true;""","""    auto storage = buffer->allocateStorage();   // nx: memory can be full

    if (unlikely(!storage))
      return false;

    this->invalidateBuffer(buffer, std::move(storage));
    return true;"""),
("""    this->invalidateBuffer(&buffer, buffer.allocateStorage());
    return cmdBuffer;""","""    auto storage = buffer.allocateStorage();

    if (unlikely(!storage))
      return DxvkCmdBuffer::ExecBuffer;

    this->invalidateBuffer(&buffer, std::move(storage));
    return cmdBuffer;""")])
