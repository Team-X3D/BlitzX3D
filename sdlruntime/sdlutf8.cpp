#include "std.h"
#include "sdlutf8.h"
#include <sstream>
#include <format>

int UTF8::measureCodepoint(char chr) {
	if ((chr & 0x80) == 0x00) {
		//first bit is 0: treat as ASCII
		return 1;
	}

	//first bit is 1, number of consecutive 1 bits at the start is length of codepoint
	int len = 0;
	while (((chr >> (7 - len)) & 0x01) == 0x01) {
		len++;
		if (len > 8) return 8; // invalid!
	}
	return len;
}

int UTF8::decodeCharacter(const char* buf, int index) {
	int len = measureCharacter(buf, index);
	if (len == 1) {
		return (unsigned char)buf[index];
	}
	else {
		//decode first byte by skipping all bits that indicate the length of the codepoint
		unsigned char c = (unsigned char)buf[index];
		int newChar = c & (0x7f >> len);
		for (int j = 1; j < len; j++) {
			//decode all of the following bytes, fixed 6 bits per byte
			newChar = (newChar << 6) | (((unsigned char)buf[index + j]) & 0x3f);
		}
		return newChar;
	}
}

int UTF8::measureCharacter(const char* buf, int index) {
	unsigned char c = (unsigned char)buf[index];
	if (c == 0 || (c & 0x80) == 0) return 1;
	int len = measureCodepoint((char)c);
	if (len < 2 || len > 4) return 1;
	for (int j = 1; j < len; j++) {
		unsigned char d = (unsigned char)buf[index + j];
		if (d == 0 || (d & 0xC0) != 0x80) return 1;
	}
	return len;
}

int UTF8::encodeCharacter(int chr, char* result) {
	//fits in standard ASCII, just return the char as-is
	if ((chr & 0x7f) == chr) {
		if (result != nullptr) { result[0] = chr; }
		return 1;
	}

	int len = 1;

	//determine most of the bytes after the first one
	while ((chr & (~0x3f)) != 0x00) {
		if (result != nullptr) { result[len - 1] = 0x80 | (chr & 0x3f); }
		chr >>= 6;
		len++;
	}

	//determine the remaining byte(s): if the number of free bits in
	//the first byte isn't enough to fit the remaining bits,
	//add another byte
	char firstByte = 0x00;
	for (int i = 0; i < len; i++) {
		firstByte |= (0x1 << (7 - i));
	}

	if (((firstByte | (0x1 << (7 - len))) & chr) == 0x00) {
		//it fits!
		firstByte = firstByte | chr;
		if (result != nullptr) { result[len - 1] = firstByte; }
	}
	else {
		//it doesn't fit: add another byte
		if (result != nullptr) { result[len - 1] = 0x80 | (chr & 0x3f); }
		chr >>= 6;
		firstByte = (firstByte | (0x1 << (7 - len))) | chr;
		len++;
		if (result != nullptr) { result[len - 1] = firstByte; }
	}

	if (result != nullptr) {
		//flip the result
		for (int i = 0; i < len / 2; i++) {
			char b = result[i];
			result[i] = result[len - 1 - i];
			result[len - 1 - i] = b;
		}
	}

	return len;
}

std::string UTF8::convertToUtf8(const std::string& str) {
	UINT nLen = MultiByteToWideChar(GetACP(), NULL, str.c_str(), -1, NULL, NULL);
	WCHAR* wszBuffer = new WCHAR[nLen + 1];
	nLen = MultiByteToWideChar(GetACP(), NULL, str.c_str(), -1, wszBuffer, nLen);
	wszBuffer[nLen] = 0;

	nLen = WideCharToMultiByte(CP_UTF8, NULL, wszBuffer, -1, NULL, NULL, NULL, NULL);
	CHAR* szBuffer = new CHAR[nLen + 1];
	nLen = WideCharToMultiByte(CP_UTF8, NULL, wszBuffer, -1, szBuffer, nLen, NULL, NULL);
	szBuffer[nLen] = 0;

	std::string converted = szBuffer;
	delete[] wszBuffer;
	delete[] szBuffer;
	return converted;
}

std::string UTF8::convertToAnsi(const std::string& str) {
	UINT nLen = MultiByteToWideChar(CP_UTF8, NULL, str.c_str(), -1, NULL, NULL);
	WCHAR* wszBuffer = new WCHAR[nLen + 1];
	nLen = MultiByteToWideChar(CP_UTF8, NULL, str.c_str(), -1, wszBuffer, nLen);
	wszBuffer[nLen] = 0;

	nLen = WideCharToMultiByte(GetACP(), NULL, wszBuffer, -1, NULL, NULL, NULL, NULL);
	CHAR* szBuffer = new CHAR[nLen + 1];
	nLen = WideCharToMultiByte(GetACP(), NULL, wszBuffer, -1, szBuffer, nLen, NULL, NULL);
	szBuffer[nLen] = 0;

	std::string converted = szBuffer;
	delete[] szBuffer;
	delete[] wszBuffer;
	return converted;
}

bool UTF8::isValidUtf8String(const std::string& str) {
	for (size_t i = 0; i < str.size();) {
		int counts = measureCodepoint(str[i]);
		if (counts > 4) return false;
		for (size_t j = 1; j < counts; j++)
		{
			if ((str[i + 1] & 0xC0) != 0x80) return false;
		}
		i += counts;
	}
	return true;
}

int UTF8::length(const std::string& str) {
	int utf8Len = 0;
	for (int i = 0; i < str.size();) {
		utf8Len++;
		i += measureCharacter(str.c_str(), i);
	}
	return utf8Len;
}

int UTF8::find(const std::string& str, const std::string& sstr, int from) {
	int utf8Index = 0;
	int bytesFrom = -1;
	for (int i = 0; i < str.size();) {
		if (from == utf8Index) {
			bytesFrom = i;
			break;
		}
		utf8Index++;
		i += measureCharacter(str.c_str(), i);
	}
	if (bytesFrom < 0) { return -1; }
	int bytesResult = str.find(sstr, bytesFrom);
	int result = -1;
	for (int i = bytesFrom; i < str.size();) {
		if (bytesResult == i) {
			result = utf8Index;
			break;
		}
		utf8Index++;
		i += measureCharacter(str.c_str(), i);
	}
	return result;
}

void UTF8::popBack(std::string& str) {
	for (int i = str.size() - 1; i >= 0; i--) {
		char chr = str[i];
		str.pop_back();
		if (((chr & 0x80) == 0) || ((chr & 0xc0) == 0xc0)) {
			break;
		}
	}
}

std::string UTF8::substr(const std::string& str, int start, int length) {
	int utf8Index = 0;
	int bytesStart = str.size();
	int bytesLength = str.size();
	for (int i = 0; i < str.size();) {
		if (start == utf8Index) {
			bytesStart = i;
		}
		if ((start + length) == utf8Index) {
			bytesLength = i - bytesStart;
			break;
		}
		utf8Index++;
		i += measureCharacter(str.c_str(), i);
	}
	return str.substr(bytesStart, bytesLength);
}

std::wstring UTF8::convertToUtf16(const std::string& str) {
	if (str.empty()) return L"";

	int n = MultiByteToWideChar(CP_UTF8, 0, str.c_str(), (int)str.size(), nullptr, 0);
	if (n <= 0) return L"";

	std::wstring result(n, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, str.c_str(), (int)str.size(), result.data(), n);
	return result;
}

std::string UTF8::convertFromUtf16(const std::wstring& str) {
	if (str.empty()) return "";

	int n = WideCharToMultiByte(CP_UTF8, 0, str.c_str(), (int)str.size(), nullptr, 0, nullptr, nullptr);
	if (n <= 0) return "";

	std::string result(n, '\0');
	WideCharToMultiByte(CP_UTF8, 0, str.c_str(), (int)str.size(), result.data(), n, nullptr, nullptr);
	return result;
}

std::string UTF8::convertToAnsi(const std::wstring& str) {
	if (str.empty()) return "";

	int n = WideCharToMultiByte(CP_ACP, 0, str.c_str(), (int)str.size(), nullptr, 0, nullptr, nullptr);
	if (n <= 0) return "";

	std::string result(n, '\0');
	WideCharToMultiByte(CP_ACP, 0, str.c_str(), (int)str.size(), result.data(), n, nullptr, nullptr);
	return result;
}

std::string UTF8::replaceAll(const std::string_view& str, const std::string_view& pattern, const std::string_view& newpat) {
	std::string result;
	result.reserve(str.size());

	size_t pos = 0;
	size_t prev_pos = 0;

	while ((pos = str.find(pattern, pos)) != std::string::npos) {
		result.append(str.substr(prev_pos, pos - prev_pos));
		result.append(newpat);
		pos += pattern.size();
		prev_pos = pos;
	}

	result.append(str.substr(prev_pos));
	return result;
}

std::string UTF8::getSystemFontFile(const std::string& faceName) {
	static LPCWSTR fontRegistryPath = L"Software\\Microsoft\\Windows NT\\CurrentVersion\\Fonts";
	HKEY hKey;
	LONG result;
	std::wstring wsFaceName = UTF8::convertToUtf16(faceName);

	// Open Windows font registry key
	result = RegOpenKeyExW(HKEY_LOCAL_MACHINE, fontRegistryPath, 0, KEY_READ, &hKey);
	if (result != ERROR_SUCCESS) {
		return "";
	}

	DWORD maxValueNameSize, maxValueDataSize;
	result = RegQueryInfoKeyW(hKey, 0, 0, 0, 0, 0, 0, 0, &maxValueNameSize, &maxValueDataSize, 0, 0);
	if (result != ERROR_SUCCESS) {
		RegCloseKey(hKey);
		return "";
	}

	DWORD valueIndex = 0;
	LPWSTR valueName = new WCHAR[maxValueNameSize + 1];
	LPBYTE valueData = new BYTE[maxValueDataSize + sizeof(WCHAR)];
	DWORD valueNameSize, valueDataSize, valueType;
	std::wstring wsFontFile;

	std::wstring winDir;
	{
		UINT size = GetWindowsDirectoryW(0, 0);
		if(size) {
			winDir.resize(size);
			UINT n = GetWindowsDirectoryW(winDir.data(), size);
			if(n && n < size) winDir.resize(n);
			else winDir.clear();
		}
	}

	// Look for a matching font name
	do {

		valueDataSize = maxValueDataSize + sizeof(WCHAR);
		valueNameSize = maxValueNameSize + 1;

		result = RegEnumValueW(hKey, valueIndex, valueName, &valueNameSize, 0, &valueType, valueData, &valueDataSize);

		valueIndex++;

		if (result != ERROR_SUCCESS || valueType != REG_SZ) {
			continue;
		}

		std::wstring wsValueName(valueName, valueNameSize);

		// Found a match
		if (_wcsnicmp(wsFaceName.c_str(), wsValueName.c_str(), wsFaceName.length()) == 0) {

			size_t wlen = valueDataSize / sizeof(WCHAR);
			std::wstring candidate((LPWSTR)valueData, wlen);
			size_t nullPos = candidate.find(L'\0');
			if (nullPos != std::wstring::npos) candidate.resize(nullPos);

			if (candidate.empty()) continue;

			std::wstringstream ss;
			ss << winDir << L"\\Fonts\\" << candidate;
			std::wstring fullPath = ss.str();

			if (GetFileAttributesW(fullPath.c_str()) == INVALID_FILE_ATTRIBUTES) continue;

			wsFontFile = fullPath;
			break;
		}
	} while (result != ERROR_NO_MORE_ITEMS);

	delete[] valueName;
	delete[] valueData;

	RegCloseKey(hKey);

	return UTF8::convertFromUtf16(wsFontFile);
}