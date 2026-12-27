// Placeholder for the Direct3D part: says no.
__declspec(dllexport) long OpenAdapter10_2(void *a) { (void)a; return (long)0x80004005L; }
__declspec(dllexport) long OpenAdapter10(void *a) { (void)a; return (long)0x80004005L; }
__declspec(dllexport) long OpenAdapter(void *a) { (void)a; return (long)0x80004005L; }
int DllMain(void *h, unsigned r, void *x) { (void)h; (void)r; (void)x; return 1; }
