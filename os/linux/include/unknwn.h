/* os/linux/include/unknwn.h -- IUnknown and IClassFactory for the Linux build (see windows.h) */
#ifndef PORT_UNKNWN_H
#define PORT_UNKNWN_H
#include <windows.h>
EXTERN_C const IID IID_IUnknown;
EXTERN_C const IID IID_IClassFactory;
#ifdef __cplusplus
struct IUnknown {
	virtual HRESULT WINAPI QueryInterface(REFIID riid, void **object) = 0;
	virtual ULONG   WINAPI AddRef() = 0;
	virtual ULONG   WINAPI Release() = 0;
};
struct IClassFactory : IUnknown {
	virtual HRESULT WINAPI CreateInstance(IUnknown *outer, REFIID riid, void **object) = 0;
	virtual HRESULT WINAPI LockServer(BOOL lock) = 0;
};
typedef IUnknown *LPUNKNOWN;
typedef IClassFactory *LPCLASSFACTORY;
#else
typedef struct IUnknown IUnknown, *LPUNKNOWN;
#endif
#endif
