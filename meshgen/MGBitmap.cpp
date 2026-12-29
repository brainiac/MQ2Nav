//
// MGBitmap.cpp
//

#include "pch.h"
#include "MGBitmap.h"
#include "Application.h"

#include "bimg/decode.h"
#include "spdlog/spdlog.h"

extern bx::AllocatorI* g_allocator;

static void ImageReleaseCallback(void* ptr, void* userData)
{
	(void)ptr;
	bimg::ImageContainer* imageContainer = static_cast<bimg::ImageContainer*>(userData);
	bimg::imageFree(imageContainer);
}

MGBitmap::MGBitmap()
{
	s_liveCount.fetch_add(1, std::memory_order_relaxed);
}

MGBitmap::~MGBitmap()
{
	if (bgfx::isValid(m_textureHandle))
	{
		bgfx::destroy(m_textureHandle);
		m_textureHandle = BGFX_INVALID_HANDLE;
		s_textureCount.fetch_sub(1, std::memory_order_relaxed);
	}
	s_liveCount.fetch_sub(1, std::memory_order_relaxed);
}

void MGBitmap::SetRawData(std::unique_ptr<char[]> rawData, size_t rawDataSize)
{
	m_rawData = std::move(rawData);
	m_rawDataSize = rawDataSize;
}

bgfx::TextureHandle MGBitmap::GetTextureHandle()
{
	if (!m_uploadAttempted && m_rawDataSize != 0)
	{
		assert(Application::IsMainThread());
		m_uploadAttempted = true;
		UploadTexture();
	}
	return m_textureHandle;
}

void MGBitmap::UploadTexture()
{

	// Parse the image data using bimg
	bimg::ImageContainer* imageContainer = bimg::imageParse(
		g_allocator,
		m_rawData.get(),
		static_cast<uint32_t>(m_rawDataSize));

	if (!imageContainer)
	{
		SPDLOG_ERROR("MGBitmap::UploadTexture: Failed to parse image data for {}", GetFileName());
		return;
	}

	if (!imageContainer->m_cubeMap && imageContainer->m_depth <= 1
		&& !bgfx::isTextureValid(0, false, imageContainer->m_numLayers,
			static_cast<bgfx::TextureFormat::Enum>(imageContainer->m_format), BGFX_TEXTURE_NONE))
	{
		bimg::imageFree(imageContainer);
		SPDLOG_ERROR("Unsupported texture format for {}", GetFileName());
		return;
	}

	// Create bgfx memory reference
	const bgfx::Memory* mem = bgfx::makeRef(
		imageContainer->m_data,
		imageContainer->m_size,
		ImageReleaseCallback,
		imageContainer);

	uint64_t flags = BGFX_TEXTURE_NONE | BGFX_SAMPLER_NONE | BGFX_SAMPLER_MAG_ANISOTROPIC
		| BGFX_SAMPLER_MIN_ANISOTROPIC;

	if (imageContainer->m_cubeMap)
	{
		m_textureHandle = bgfx::createTextureCube(
			static_cast<uint16_t>(imageContainer->m_width),
			1 < imageContainer->m_numMips,
			imageContainer->m_numLayers,
			static_cast<bgfx::TextureFormat::Enum>(imageContainer->m_format),
			flags,
			mem);
	}
	else if (1 < imageContainer->m_depth)
	{
		m_textureHandle = bgfx::createTexture3D(
			static_cast<uint16_t>(imageContainer->m_width),
			static_cast<uint16_t>(imageContainer->m_height),
			static_cast<uint16_t>(imageContainer->m_depth),
			1 < imageContainer->m_numMips,
			static_cast<bgfx::TextureFormat::Enum>(imageContainer->m_format),
			flags,
			mem);
	}
	else
	{
		m_textureHandle = bgfx::createTexture2D(
			static_cast<uint16_t>(imageContainer->m_width),
			static_cast<uint16_t>(imageContainer->m_height),
			1 < imageContainer->m_numMips,
			imageContainer->m_numLayers,
			static_cast<bgfx::TextureFormat::Enum>(imageContainer->m_format),
			flags,
			mem);
	}

	if (bgfx::isValid(m_textureHandle))
	{
		s_textureCount.fetch_add(1, std::memory_order_relaxed);
		bgfx::setName(m_textureHandle, GetFileName().c_str(), static_cast<int32_t>(GetFileName().length()));
		SPDLOG_DEBUG("Created texture for {}", GetFileName());
	}
	else
	{
		SPDLOG_ERROR("Failed to create bgfx texture for {}", GetFileName());
	}
}
