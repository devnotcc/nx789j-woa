// how fast the CPU writes to and reads from each memory type of the Vulkan driver
#define VK_NO_PROTOTYPES
#include <windows.h>
#include <vulkan/vulkan.h>
#include <stdio.h>
#define N (1<<16)
__attribute__((noinline)) static void st(volatile DWORD *p, DWORD v){ for(int i=0;i<N;i+=4){ p[i]=v; p[i+1]=v+1; p[i+2]=v+2; p[i+3]=v+3; } }
__attribute__((noinline)) static DWORD ld(volatile DWORD *p){ DWORD s=0; for(int i=0;i<N;i+=4) s+=p[i]+p[i+1]+p[i+2]+p[i+3]; return s; }
static double T(void){ LARGE_INTEGER a,f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return a.QuadPart*1e9/f.QuadPart; }
int main(int c, char **v){ HMODULE m=LoadLibraryA(c>1?v[1]:"vulkan-1.dll"); PFN_vkGetInstanceProcAddr g=(void*)GetProcAddress(m,"vkGetInstanceProcAddr"); if(!g) g=(void*)GetProcAddress(m,"vk_icdGetInstanceProcAddr"); if(!g){ puts("no driver"); return 1; }
  #define I(n) PFN_##n n=(PFN_##n)g(in,#n)
  VkInstance in=0; PFN_vkCreateInstance ci=(void*)g(0,"vkCreateInstance"); VkInstanceCreateInfo ii={VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO}; if(ci(&ii,0,&in)) return 2;
  I(vkEnumeratePhysicalDevices); I(vkCreateDevice); I(vkGetPhysicalDeviceMemoryProperties); I(vkAllocateMemory); I(vkMapMemory); uint32_t n=1; VkPhysicalDevice p; vkEnumeratePhysicalDevices(in,&n,&p);
  float q=1; VkDeviceQueueCreateInfo qi={VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,0,0,0,1,&q}; VkDeviceCreateInfo di={VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,0,0,1,&qi}; VkDevice d; if(vkCreateDevice(p,&di,0,&d)) return 3;
  VkPhysicalDeviceMemoryProperties mp; vkGetPhysicalDeviceMemoryProperties(p,&mp); volatile DWORD sink=0; SetThreadPriority(GetCurrentThread(),2);
  for(uint32_t t=0;t<mp.memoryTypeCount;t++){ VkMemoryAllocateInfo ai={VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,0,N*4,t}; VkDeviceMemory dm; DWORD *w=0; if(vkAllocateMemory(d,&ai,0,&dm)||vkMapMemory(d,dm,0,N*4,0,(void**)&w)){ printf("type %u refused\n",t); continue; }
    double a=1e18,b=1e18; for(int r=0;r<60;r++){ double x=T(); st(w,r); x=T()-x; if(x<a)a=x; x=T(); sink+=ld(w); x=T()-x; if(x<b)b=x; }
    printf("type %u flags %02x: write %.3f ns, read %.3f ns per word\n",t,mp.memoryTypes[t].propertyFlags,a/N,b/N); }
  return 0; }
