//
// MGBitmap.h
//

#pragma once

#include "eqglib/eqg_material.h"

#include "bgfx/bgfx.h"

#include <atomic>
#include <cstdint>
#include <memory>

// Engine-specific bitmap subclass that stores bgfx texture data.
class MGBitmap : public eqg::Bitmap
{
public:
	MGBitmap();
	virtual ~MGBitmap() override;

	static uint32_t GetLiveCount() { return s_liveCount.load(std::memory_order_relaxed); }
	static uint32_t GetTextureCount() { return s_textureCount.load(std::memory_order_relaxed); }

	bgfx::TextureHandle GetTextureHandle();
	bool HasValidTexture() const { return bgfx::isValid(m_textureHandle); }

	// Archive loading only needs the source data. GPU upload waits for the first draw.
	bool LoadTexture() override { return m_rawData && m_rawDataSize != 0; }

	virtual char* GetRawData() const override { return m_rawData.get(); }
	size_t GetRawDataSize() const override { return m_rawDataSize; }
	virtual void SetRawData(std::unique_ptr<char[]> rawData, size_t rawDataSize) override;

private:
	inline static std::atomic<uint32_t> s_liveCount{ 0 };
	inline static std::atomic<uint32_t> s_textureCount{ 0 };

	void UploadTexture();
	bool m_uploadAttempted = false;
	bgfx::TextureHandle m_textureHandle = BGFX_INVALID_HANDLE;
	std::unique_ptr<char[]> m_rawData;
	size_t m_rawDataSize = 0;
};
