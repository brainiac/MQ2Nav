//
// MGBitmap.h
//

#pragma once

#include "eqglib/eqg_material.h"

#include "bgfx/bgfx.h"

#include <memory>

// Engine-specific bitmap subclass that stores bgfx texture data.
class MGBitmap : public eqg::Bitmap
{
public:
	MGBitmap();
	virtual ~MGBitmap() override;

	bgfx::TextureHandle GetTextureHandle();
	bool HasValidTexture() const { return bgfx::isValid(m_textureHandle); }

	// Archive loading only needs the source data. GPU upload waits for the first draw.
	bool LoadTexture() override { return m_rawData && m_rawDataSize != 0; }

	virtual char* GetRawData() const override { return m_rawData.get(); }
	size_t GetRawDataSize() const override { return m_rawDataSize; }
	virtual void SetRawData(std::unique_ptr<char[]> rawData, size_t rawDataSize) override;

private:
	void UploadTexture();
	bool m_uploadAttempted = false;
	bgfx::TextureHandle m_textureHandle = BGFX_INVALID_HANDLE;
	std::unique_ptr<char[]> m_rawData;
	size_t m_rawDataSize = 0;
};
