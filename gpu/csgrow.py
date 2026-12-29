# In WSL: python3 csgrow.py <mesa>/src/freedreno/vulkan/tu_cs.cc. When memory is short a command buffer grows by what it needs instead of by double:
# without a new buffer the next write goes to address 0 (CS2, 2026-12-29).
import sys
for f in sys.argv[1:]:
    s=open(f).read()
    if 'only what is needed' in s: print('already',f); continue
    a="""      VkResult result = tu_cs_add_bo(cs, new_size);
      if (result != VK_SUCCESS)
         return result;

      if (cs->cond_stack_depth) {"""
    assert s.count(a)==1,f
    b=a.replace("""      if (result != VK_SUCCESS)
""","""      if (result != VK_SUCCESS && new_size > MAX2(reserved_size, 4096u)) {
         /* memory is short: only what is needed */
         new_size = MAX2(reserved_size, 4096u);
         result = tu_cs_add_bo(cs, new_size);
      }
      if (result != VK_SUCCESS)
""",1)
    open(f,'w').write(s.replace(a,b)); print('done',f)
