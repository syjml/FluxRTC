//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUXUTIL_SYS_FLUXLIBHANDLE_H_
#define INCLUDE_FLUXUTIL_SYS_FLUXLIBHANDLE_H_

class FluxLibHandle {
public:
	FluxLibHandle() = default;
	~FluxLibHandle();

	FluxLibHandle(const FluxLibHandle&) = delete;
	FluxLibHandle& operator=(const FluxLibHandle&) = delete;
	FluxLibHandle(FluxLibHandle&& other) noexcept;
	FluxLibHandle& operator=(FluxLibHandle&& other) noexcept;

	void* loadObject(const char* sofile);
	void* loadSysObject(const char* sofile);
	void* loadFunction(const char* name);
	void unloadObject();

	[[nodiscard]] bool isLoaded() const noexcept { return handle_ != nullptr; }
	static const char* lastError();

private:
	void* handle_ = nullptr;
};

#endif /* INCLUDE_FLUXUTIL_SYS_FLUXLIBHANDLE_H_ */
