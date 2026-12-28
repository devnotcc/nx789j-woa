# Direct3D 9 for nxd3d: changes to the bundled DXVK 3.1 and the build rules.   usage (in ~/wintc/nxd3d): python3 nine_port.py     Can be run again.
import re,os,shutil
X='thirdparty/dxvk/src/'
def patch(f, mark, *rs):
    s=open(f).read()
    if mark in s: print('already',f); return
    for a,b in rs:
        assert s.count(a)==1,(f,s.count(a),a); s=s.replace(a,b)
    assert mark in s,(f,mark)
    open(f,'w').write(s); print('ok',f)

patch(X+'d3d9/d3d9_interface.h','nx 9',
 ('''    D3D9Adapter* GetAdapter(UINT Ordinal) {''','''    // nx 9: inside the display driver, on an instance made by it
    D3D9InterfaceEx(const DxvkInstanceImportInfo& args);

    D3D9Adapter* GetAdapter(UINT Ordinal) {'''),
 ('''    bool m_unlockAdditionalFormats = false;''','''    bool m_unlockAdditionalFormats = false;
    bool m_nxOwn = false;'''))
patch(X+'d3d9/d3d9_interface.cpp','nx 9',
 ('''  D3D9InterfaceEx::~D3D9InterfaceEx() {
    g_dxvkInstance.release();''','''  // nx 9
  D3D9InterfaceEx::D3D9InterfaceEx(const DxvkInstanceImportInfo& args)
    : m_instance           ( new DxvkInstance(args, DxvkInstanceFlag::ClientApiIsD3D9) )
    , m_legacyD3DBridge    ( this )
    , m_d3d9Options        ( nullptr, m_instance->config() )
    , m_d3d9Interop        ( this )
    , m_d3d9VkExtInterface ( this ) {
    m_nxOwn = true;
    if (m_instance->adapterCount())
      m_adapters.emplace_back(new D3D9Adapter(this, nullptr, m_instance, m_instance->enumAdapters(0), 0, 0));
  }


  D3D9InterfaceEx::~D3D9InterfaceEx() {
    if (!m_nxOwn) g_dxvkInstance.release();'''))
patch(X+'d3d9/d3d9_device.h','nx 9',
 ('''    friend class D3D9SwapChainEx;
''','''    friend class D3D9SwapChainEx;
    friend struct NxNine; // nx 9
'''),
 ('''  private:

    template<bool AllowFlush = true, typename Cmd>
    void EmitCs(Cmd&& command) {''','''    // nx 9: the next picture is not new memory but this one; the runtime above has checked what it asks for
    VkImage NxGiven = VK_NULL_HANDLE;
    bool    NxDdi   = false;

  private:

    template<bool AllowFlush = true, typename Cmd>
    void EmitCs(Cmd&& command) {'''))
patch(X+'d3d9/d3d9_device.cpp','NxDdi',
 ('if (unlikely(!dstIsSurface && !dstHasAttachmentUsage))','if (unlikely(!NxDdi && !dstIsSurface && !dstHasAttachmentUsage))'),
 ('if (unlikely((!dstHasAttachmentUsage && (!dstIsSurface || !srcIsSurface || srcHasAttachmentUsage)) &&','if (unlikely(!NxDdi && (!dstHasAttachmentUsage && (!dstIsSurface || !srcIsSurface || srcHasAttachmentUsage)) &&'),
 ('''      if (unlikely(m_inScene))
        return D3DERR_INVALIDCALL;
    }

    // Copies would only work if the extents match. (ie. no stretching)''','''      if (unlikely(m_inScene && !NxDdi))
        return D3DERR_INVALIDCALL;
    }

    // Copies would only work if the extents match. (ie. no stretching)'''))
patch(X+'d3d9/d3d9_common_texture.cpp','NxGiven',
 ('''    return m_device->GetDXVKDevice()->createImage(imageInfo, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  }


  Rc<DxvkImage> D3D9CommonTexture::CreateResolveImage() const {''','''    if (m_device->NxGiven) {
      imageInfo.shared = true;
      imageInfo.layout = VK_IMAGE_LAYOUT_GENERAL;
      return m_device->GetDXVKDevice()->importImage(imageInfo, m_device->NxGiven, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    }

    return m_device->GetDXVKDevice()->createImage(imageInfo, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
  }


  Rc<DxvkImage> D3D9CommonTexture::CreateResolveImage() const {'''))
# Fixed vertex and index buffers: Windows keeps the data itself, so the copy the CPU writes to is only made when a program locks the buffer (CS:GO: 350 MB of its 4 GB of addresses)
patch(X+'d3d9/d3d9_common_buffer.cpp','nx lazy',
 ('''    if (m_mapMode == D3D9_COMMON_BUFFER_MAP_MODE_BUFFER)
      m_stagingBuffer = CreateStagingBuffer();
''','''    // nx lazy: the runtime above keeps the data itself
    m_nxLazy = m_parent->NxDdi && m_desc.Pool == D3DPOOL_DEFAULT && m_mapMode == D3D9_COMMON_BUFFER_MAP_MODE_BUFFER;
    if (m_mapMode == D3D9_COMMON_BUFFER_MAP_MODE_BUFFER && !m_nxLazy)
      m_stagingBuffer = CreateStagingBuffer();
'''),
 ('''  D3D9CommonBuffer::~D3D9CommonBuffer() {''','''  void D3D9CommonBuffer::NxMap() {
    if (!m_nxLazy)
      return;

    m_stagingBuffer = CreateStagingBuffer();
    m_allocation = m_stagingBuffer->storage();
    std::memset(m_allocation->mapPtr(), 0, m_desc.Size);
    m_nxLazy = false;
  }


  D3D9CommonBuffer::~D3D9CommonBuffer() {'''))
patch(X+'d3d9/d3d9_common_buffer.h','NxMap',
 ('''    inline DWORD GetMapFlags() const      { return m_mapFlags; }''','''    void NxMap();
    bool NxLazy() const { return m_nxLazy; }

    inline DWORD GetMapFlags() const      { return m_mapFlags; }'''),
 ('''    bool                        m_uploadAtDraw = false;
''','''    bool                        m_uploadAtDraw = false;
    bool                        m_nxLazy = false;
'''))
patch(X+'d3d9/d3d9_initializer.cpp','NxLazy',
 ('''    if (pBuffer->GetMapMode() == D3D9_COMMON_BUFFER_MAP_MODE_BUFFER)
''','''    if (pBuffer->GetMapMode() == D3D9_COMMON_BUFFER_MAP_MODE_BUFFER && !pBuffer->NxLazy())
'''))
patch(X+'d3d9/d3d9_device.cpp','NxMap',
 ('''    auto& desc = *pResource->Desc();

    // Ignore DISCARD if NOOVERWRITE or READONLY is set''','''    pResource->NxMap();

    auto& desc = *pResource->Desc();

    // Ignore DISCARD if NOOVERWRITE or READONLY is set'''))
# The picture for the panel can be turned: 1 = 90 degrees clockwise, 2 = 180, 3 = 270
patch(X+'dxvk/dxvk_swapchain_blitter.h','nxTurn',
 ('''      uint32_t   samplerCursor;
    };

    struct CursorSpecConstants {''','''      uint32_t   samplerCursor;
      uint32_t   turn;
    };

    struct CursorSpecConstants {'''),
 ('''    ~DxvkSwapchainBlitter();
''','''    ~DxvkSwapchainBlitter();

    uint32_t nxTurn = 0u;
'''))
patch(X+'dxvk/dxvk_swapchain_blitter.cpp','nxTurn',
 ('key.needsBlit = dstRect.extent != srcRect.extent;','key.needsBlit = nxTurn || dstRect.extent != srcRect.extent;'),
 ('    args.samplerCursor = cursorSampler;\n','    args.samplerCursor = cursorSampler;\n    args.turn = nxTurn;\n'),
 ('''    if (srcRect.extent != dstRect.extent)
      attachmentInfo.loadOp''','''    if (srcRect.extent != dstRect.extent || dstRect.extent.width < dstExtent.width || dstRect.extent.height < dstExtent.height)
      attachmentInfo.loadOp'''))
patch(X+'dxvk/shaders/dxvk_present_common.glsl','nx_turn',
 ('''  uint sampler_cursor;
};
''','''  uint sampler_cursor;
  uint turn;
};

vec2 nx_turn(vec2 c) {
  return turn == 1u ? vec2(c.y, 1.0f - c.x) : turn == 2u ? 1.0f - c : turn == 3u ? vec2(1.0f - c.y, c.x) : c;
}
'''))
patch(X+'dxvk/shaders/dxvk_present_frag_blit.frag','nx_turn',
 ('vec2(src_extent) * i_coord;','vec2(src_extent) * nx_turn(i_coord);'),
 ('vec2 delta = vec2(dFdx(coord.x), dFdy(coord.y));','vec2 delta = abs(dFdx(coord)) + abs(dFdy(coord));'),
 ('lessThan(delta, vec2(1.0f))','lessThan(delta, vec2(1.001f))'))
patch(X+'dxvk/shaders/dxvk_present_frag_ms_blit.frag','nx_turn',
 ('vec2(src_extent) * i_coord;','vec2(src_extent) * nx_turn(i_coord);'))

mb=open(X+'d3d9/meson.build').read()
src=[x for x in re.findall(r"'(d3d9_\w+\.cpp)'",mb) if x!='d3d9_main.cpp']
sh=re.findall(r"'(shaders/\w+\.\w+)'",mb)
patch('thirdparty/Makefile.dxvk','D3D9_SRC',
 ('''    $(BUILD_DIR)/src/d3d11/shaders \\
''','''    $(BUILD_DIR)/src/d3d11/shaders \\
    $(BUILD_DIR)/src/d3d9/shaders \\
'''),
 ('''DXVK_SHADER_HEADERS := $(addprefix $(BUILD_DIR)/,$(addsuffix .h,$(basename $(DXVK_SHADERS) $(D3D11_SHADERS))))''',
  'D3D9_SHADERS = \\\n'+' \\\n'.join('    src/d3d9/'+x for x in sh)+'\n\nD3D9_SRC = \\\n'+' \\\n'.join('    src/d3d9/'+x for x in src)+
  '''

DXVK_SHADER_HEADERS := $(addprefix $(BUILD_DIR)/,$(addsuffix .h,$(basename $(DXVK_SHADERS) $(D3D11_SHADERS) $(D3D9_SHADERS))))'''),
 ('''$(BUILD_DIR)/dxvk-dxgi.a: $(DXGI_OBJS)''','''D3D9_OBJS := $(addprefix $(BUILD_DIR)/,$(addsuffix .o,$(basename $(D3D9_SRC))))
$(BUILD_DIR)/dxvk-d3d9.a: $(D3D9_OBJS)
	$(AR) rcs $@ $^

$(BUILD_DIR)/dxvk-dxgi.a: $(DXGI_OBJS)'''))
s=open('thirdparty/Makefile.dxvk').read()
if 'src/wsi' not in s:
    s=s.replace('D3D9_SRC = \\\n','D3D9_SRC = \\\n'+''.join('    src/wsi/%s \\\n'%x for x in ('wsi_platform.cpp','win32/wsi_monitor_win32.cpp','win32/wsi_platform_win32.cpp','win32/wsi_window_win32.cpp')))
    s=s.replace('    DXVK_BUILD_UMD\n','    DXVK_BUILD_UMD \\\n    DXVK_WSI_WIN32\n',1)
    open('thirdparty/Makefile.dxvk','w').write(s); print('ok wsi')
patch('Makefile','nine.o',
 ('LIBS=version gdi32\n','LIBS=version gdi32 setupapi\n'),
 ('nxvk.o dxvk.o)','nxvk.o dxvk.o nine.o)'),
 ('DXVK_LIBS=$(BUILD_DIR)/dxvk-d3d11.a','DXVK_LIBS=$(BUILD_DIR)/dxvk-d3d9.a $(BUILD_DIR)/dxvk-d3d11.a'))
D='/mnt/c/zte/woa-redmagic/gpu/d9/'
for f in ('nine.h','nine.cpp','nine_res.inc','nine_dxgi.inc','nine_dev.inc'):
    if os.path.exists(D+f): shutil.copy(D+f,f)
for f,i in (('resource.c','nine_res.inc'),('dxgi.c','nine_dxgi.inc'),('device.c','nine_dev.inc')):
    s=open(f).read()
    if i not in s: open(f,'a').write('\n#include "%s"\n'%i); print('ok',f)
s=open('nxd3d.def').read()
if 'OpenAdapter\n' not in s: open('nxd3d.def','w').write(s.rstrip()+'\n    OpenAdapter\n')
