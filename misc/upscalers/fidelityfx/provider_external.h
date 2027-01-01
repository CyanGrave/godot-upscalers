/**************************************************************************/
/*  provider_external.h                                                   */
/**************************************************************************/
/* Part of godot-upscalers, a fork of Godot Engine. Same license (MIT).   */
/**************************************************************************/

#pragma once

// AMD's drivers for Windows can bring their own, newer FSR. The source for that is not part of the SDK, and there is nothing like it on Linux.
// Included by ffx_provider.h (build.sh adds that line), which needs the class.
class ffxProviderExternal : public ffxProvider {
public:
	ffxProviderExternal(void *, uint64_t) :
			ffxProvider(0, 0, "") {}

	bool Valid() const { return false; }
	uint64_t GetId() const { return 0; }

	virtual bool CanProvide(uint64_t) const override { return false; }
	virtual bool IsSupported(void *) const override { return false; }
	virtual ffxReturnCode_t CreateContext(ffxContext *, ffxCreateContextDescHeader *, Allocator &) override { return FFX_API_RETURN_NO_PROVIDER; }
	virtual ffxReturnCode_t DestroyContext(ffxContext *, Allocator &) override { return FFX_API_RETURN_NO_PROVIDER; }
	virtual ffxReturnCode_t Configure(ffxContext *, const ffxConfigureDescHeader *) const override { return FFX_API_RETURN_NO_PROVIDER; }
	virtual ffxReturnCode_t Query(ffxContext *, ffxQueryDescHeader *) const override { return FFX_API_RETURN_NO_PROVIDER; }
	virtual ffxReturnCode_t Dispatch(ffxContext *, const ffxDispatchDescHeader *) const override { return FFX_API_RETURN_NO_PROVIDER; }
};
