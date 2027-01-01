//
// Utilities.cpp
//

#include "Utilities.h"

#include <zlib.h>
#include <cstdio>

#if !defined(WIN32_LEAN_AND_MEAN)
#define WIN32_LEAN_AND_MEAN
#endif

#include <Windows.h>

//============================================================================

bool CompressMemory(void* in_data, size_t in_data_size, std::vector<uint8_t>& out_data)
{
	std::vector<uint8_t> buffer;

	const size_t BUFSIZE = 128 * 1024;
	uint8_t temp_buffer[BUFSIZE];

	z_stream strm;
	strm.zalloc = 0;
	strm.zfree = 0;
	strm.next_in = reinterpret_cast<uint8_t *>(in_data);
	strm.avail_in = (uInt)in_data_size;
	strm.next_out = temp_buffer;
	strm.avail_out = BUFSIZE;

	deflateInit(&strm, Z_DEFAULT_COMPRESSION);

	while (strm.avail_in != 0)
	{
		int res = deflate(&strm, Z_NO_FLUSH);
		if (res != Z_OK)
			return false;

		if (strm.avail_out == 0)
		{
			buffer.insert(buffer.end(), temp_buffer, temp_buffer + BUFSIZE);
			strm.next_out = temp_buffer;
			strm.avail_out = BUFSIZE;
		}
	}

	int deflate_res = Z_OK;
	while (deflate_res == Z_OK)
	{
		if (strm.avail_out == 0)
		{
			buffer.insert(buffer.end(), temp_buffer, temp_buffer + BUFSIZE);
			strm.next_out = temp_buffer;
			strm.avail_out = BUFSIZE;
		}
		deflate_res = deflate(&strm, Z_FINISH);
	}

	if (deflate_res != Z_STREAM_END)
		return false;

	buffer.insert(buffer.end(), temp_buffer, temp_buffer + BUFSIZE - strm.avail_out);
	deflateEnd(&strm);

	out_data.swap(buffer);
	return true;
}

bool DecompressMemory(void* in_data, size_t in_data_size, std::vector<uint8_t>& out_data,
	size_t decompressedSize)
{
	z_stream zs; // z_stream is zlib's control structure
	memset(&zs, 0, sizeof(zs));

	if (inflateInit(&zs) != Z_OK)
		return false;

	zs.next_in = (Bytef*)in_data;
	zs.avail_in = (uInt)in_data_size;

	int ret;
	const size_t BUFSIZE = 128 * 1024;
	uint8_t temp_buffer[BUFSIZE];

	// If we didn't get a decompressedSize then do an inflate but only tally the size.
	// We do this because we really don't want to make tons of allocations as we go.
	// Once we finish, we'll run the call again with the calculated size.
	bool calculateOnly = (decompressedSize == 0);

	// Otherwise we know the size and can reserve the exact amount we need.
	std::vector<uint8_t> buffer;
	buffer.reserve(decompressedSize);

	// get the decompressed bytes blockwise using repeated calls to inflate
	do {
		zs.next_out = reinterpret_cast<Bytef*>(temp_buffer);
		zs.avail_out = BUFSIZE;

		ret = inflate(&zs, 0);

		if (!calculateOnly && buffer.size() < zs.total_out) {
			buffer.insert(buffer.end(), temp_buffer, temp_buffer + zs.total_out - buffer.size());
		}

	} while (ret == Z_OK);

	decompressedSize = zs.total_out;
	inflateEnd(&zs);

	if (ret != Z_STREAM_END) return false;

	if (calculateOnly && decompressedSize != 0)
	{
		return DecompressMemory(in_data, in_data_size, out_data, decompressedSize);
	}

	out_data.swap(buffer);
	return true;
}

//----------------------------------------------------------------------------

EXTERN_C IMAGE_DOS_HEADER __ImageBase;

inline HINSTANCE GetComponentInstance()
{
	return (HINSTANCE)&__ImageBase;
}

std::string_view LoadResource(int resourceId)
{
	std::string_view ret;
	HINSTANCE hModule = GetComponentInstance();

	HRSRC hResource = FindResourceW(hModule, MAKEINTRESOURCEW(resourceId), L"TEXT");
	if (hResource)
	{
		HGLOBAL hMemory = LoadResource(hModule, hResource);
		if (hMemory)
		{
			size_t size = SizeofResource(hModule, hResource);
			void* ptr = LockResource(hMemory);

			if (ptr != nullptr)
			{
				ret = { reinterpret_cast<const char*>(ptr), size };
			}
		}
	}

	return ret;
}
