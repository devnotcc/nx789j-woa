# DXVK 3.2.1: textures made on the program's own memory (D3D9Ex, D3DPOOL_SYSTEMMEM + pSharedHandle) have packed rows.
# DXVK reported rows rounded up to 4 bytes, so programs (CS:GO's menu text, 41 bytes wide) wrote past the end of their memory.
# Run inside the DXVK tree; does nothing if already applied.
import sys
def edit(p,*rs):
    s=open(p).read()
    for a,b,n in rs:
        assert s.count(a)==n,(p,a[:70],s.count(a)); s=s.replace(a,b)
    open(p,'w').write(s)
if 'CopyImportedRows' in open('src/d3d9/d3d9_common_texture.h').read(): sys.exit()
edit('src/d3d9/d3d9_common_texture.h',("    void CopyBufferToImportedPointer();\n","""    void CopyBufferToImportedPointer();

    /**
     * \\brief Row alignment of the memory the application sees
     *
     * Memory provided by the application is tightly packed,
     * our own memory uses rows aligned to 4 bytes.
     */
    uint32_t GetPitchAlignment() const { return m_importedPointer ? 1u : 4u; }

    /**
     * \\brief Copies rows between the imported pointer and the 4 byte aligned buffer
     */
    void CopyImportedRows(bool ToBuffer);
""",1))
edit('src/d3d9/d3d9_common_texture.cpp',
("""        std::memcpy(m_buffer->mapPtr(0u), m_importedPointer, unpaddedSize);

        if (m_totalSize > unpaddedSize)
          std::memset(m_buffer->mapPtr(unpaddedSize), 0u, m_totalSize - unpaddedSize);
""","""        CopyImportedRows(true);

        if (m_totalSize > unpaddedSize)
          std::memset(m_buffer->mapPtr(unpaddedSize), 0u, m_totalSize - unpaddedSize);
""",1),
("""    // We only ever have one subresource with imported pointers
    uint32_t unpaddedSize = GetSubresourceSize(0u);
    memcpy(m_importedPointer, m_buffer->mapPtr(0u), unpaddedSize);
  }
""","""    CopyImportedRows(false);
  }


  void D3D9CommonTexture::CopyImportedRows(bool ToBuffer) {
    // We only ever have one subresource with imported pointers
    const DxvkFormatInfo* formatInfo = m_mapping.Format != VK_FORMAT_UNDEFINED
      ? lookupFormatInfo(m_mapping.Format)
      : m_device->UnsupportedFormatInfo(m_desc.Format);

    const bool multiPlane = formatInfo->flags.test(DxvkFormatFlag::MultiPlane);
    const uint32_t elementSize = multiPlane ? formatInfo->planes[0].elementSize : formatInfo->elementSize;
    const uint32_t blockWidth = multiPlane ? formatInfo->planes[0].blockSize.width : formatInfo->blockSize.width;

    const uint32_t rowSize = elementSize * ((m_desc.Width + blockWidth - 1u) / blockWidth);
    const uint32_t bufferPitch = align(rowSize, 4u);
    const uint32_t rowCount = GetSubresourceSize(0u) / bufferPitch;

    auto app = reinterpret_cast<uint8_t*>(m_importedPointer);
    auto buf = reinterpret_cast<uint8_t*>(m_buffer->mapPtr(0u));

    for (uint32_t i = 0; i < rowCount; i++) {
      if (ToBuffer)
        std::memcpy(buf + i * bufferPitch, app + i * rowSize, rowSize);
      else
        std::memcpy(app + i * rowSize, buf + i * bufferPitch, rowSize);
    }
  }
""",1))
edit('src/d3d9/d3d9_device.cpp',
("pLockedBox->RowPitch   = align(formatInfo->elementSize * blockCount.width, 4);","pLockedBox->RowPitch   = align(formatInfo->elementSize * blockCount.width, pResource->GetPitchAlignment());",1),
("pLockedBox->RowPitch   = align(planeElementSize * blockCount.width, 4);","pLockedBox->RowPitch   = align(planeElementSize * blockCount.width, pResource->GetPitchAlignment());",1),
("VkDeviceSize pitch = align(srcTexLevelExtentBlockCount.width * formatInfo->elementSize, 4);","VkDeviceSize pitch = align(srcTexLevelExtentBlockCount.width * formatInfo->elementSize, pSrcTexture->GetPitchAlignment());",1),
("VkDeviceSize pitch = align(srcBlockCount.width * formatElementSize, 4);","VkDeviceSize pitch = align(srcBlockCount.width * formatElementSize, pSrcTexture->GetPitchAlignment());",1))
# The overrun itself: setting up the texture spread the rows out inside the program's own memory. It already holds the picture.
edit('src/d3d9/d3d9_initializer.cpp',("""    if (pInitialData) {
      // Initial data is only supported""","""    if (pInitialData && mapPtr == pInitialData) {
      // The texture uses the application's memory directly, the data is already there
      return;
    } else if (pInitialData) {
      // Initial data is only supported""",1))
