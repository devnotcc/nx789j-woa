/* Only so that the DRM headers parse; nothing issues these. */
#pragma once
#define _IOC(d, g, n, l) ((unsigned)((d) << 30 | (l) << 16 | (g) << 8 | (n)))
#undef _IO
#undef _IOR
#undef _IOW
#undef _IOWR
#define _IO(g, n) _IOC(0, g, n, 0)
#define _IOR(g, n, t) _IOC(2, g, n, sizeof(t))
#define _IOW(g, n, t) _IOC(1, g, n, sizeof(t))
#define _IOWR(g, n, t) _IOC(3, g, n, sizeof(t))
