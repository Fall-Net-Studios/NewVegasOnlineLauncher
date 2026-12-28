#include "launcher.h"

#include <cstdio>
#include <iostream>
#include <stdexcept>

extern float g_Progress;

size_t WriteCallback(void* contents, size_t size, size_t nmemb, void* userp)
{
    std::string* str = static_cast<std::string*>(userp);
    str->append(static_cast<char*>(contents), size * nmemb);
    return size * nmemb;
}

static size_t write_file_cb(void* ptr, size_t size, size_t nmemb, void* stream)
{
    return fwrite(ptr, size, nmemb, static_cast<FILE*>(stream));
}

static int progress_cb(void*, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t)
{
    if (total <= 0) return 0;

    int pct = static_cast<int>((now * 100) / total);
    std::cout << "\rDownloading... " << pct << "% (" << now << "/" << total << ")" << std::flush;

    float percentDownloaded = (float)now / (float)total;
    g_Progress = 0.20f + (percentDownloaded * 0.40f);

    if (now == total)
        std::cout << "\n";

    return 0;
}

bool configureCurlCa(CURL* curl)
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    fs::path caPath = fs::path(exePath).parent_path() / L"cacert.pem";

    if (!fs::exists(caPath)) {
        errortext("cacert.pem not found next to launcher exe");
        return false;
    }

    std::string caUtf8 = caPath.string();
    curl_easy_setopt(curl, CURLOPT_CAINFO, caUtf8.c_str());
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
    return true;
}

std::string UrlEncode(const std::string& value)
{
    CURL* curl = curl_easy_init();
    if (!curl)
        return value;

    char* escaped = curl_easy_escape(curl, value.c_str(), static_cast<int>(value.size()));
    if (!escaped) {
        curl_easy_cleanup(curl);
        return value;
    }

    std::string out = escaped;
    curl_free(escaped);
    curl_easy_cleanup(curl);
    return out;
}

bool httpGet(const std::string& url, std::string& out, long timeout_seconds)
{
    CURL* curl = curl_easy_init();
    if (!curl) {
        errortext("curl init failed");
        return false;
    }

    out.clear();
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_seconds);

    if (url.rfind("https://", 0) == 0) {
        if (!configureCurlCa(curl)) {
            curl_easy_cleanup(curl);
            return false;
        }
    }

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        errortext(std::string("HTTP request failed: ") + curl_easy_strerror(res) + " (" + url + ")");
        curl_easy_cleanup(curl);
        return false;
    }

    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    if (http_code < 200 || http_code >= 300) {
        errortext("HTTP " + std::to_string(http_code) + " from " + url);
        return false;
    }

    return true;
}

bool httpPostJson(const std::string& url, const std::string& jsonBody, std::string& out,
    long timeout_seconds, const std::string& extraHeader)
{
    CURL* curl = curl_easy_init();
    if (!curl) {
        errortext("curl init failed");
        return false;
    }

    out.clear();

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Content-Type: application/json");
    if (!extraHeader.empty()) headers = curl_slist_append(headers, extraHeader.c_str());

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, jsonBody.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(jsonBody.size()));
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &out);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_seconds);

    if (url.rfind("https://", 0) == 0) {
        if (!configureCurlCa(curl)) {
            curl_slist_free_all(headers);
            curl_easy_cleanup(curl);
            return false;
        }
    }

    CURLcode res = curl_easy_perform(curl);
    if (res != CURLE_OK) {
        errortext(std::string("HTTP POST failed: ") + curl_easy_strerror(res) + " (" + url + ")");
        curl_slist_free_all(headers);
        curl_easy_cleanup(curl);
        return false;
    }

    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (http_code < 200 || http_code >= 300) {
        errortext("HTTP " + std::to_string(http_code) + " from " + url);
        return false;
    }

    return true;
}

bool downloadFile(const std::string& url, const fs::path& outPath, long timeout_seconds)
{
    CURL* curl = curl_easy_init();
    if (!curl) {
        errortext("curl init failed");
        return false;
    }

    std::error_code ec;
    fs::create_directories(outPath.parent_path(), ec);

    curl_off_t existing = 0;
    bool resume = false;

    if (fs::exists(outPath)) {
        try {
            existing = static_cast<curl_off_t>(fs::file_size(outPath));
            if (existing > 0) resume = true;
        }
        catch (...) {
            errortext("Unknown crash while checking existing download file.");
            curl_easy_cleanup(curl);
            return false;
        }
    }

    FILE* file = nullptr;
    std::wstring wpath = outPath.wstring();

    if (_wfopen_s(&file, wpath.c_str(), resume ? L"ab" : L"wb") != 0 || !file) {
        errortext("Failed to open output file");
        curl_easy_cleanup(curl);
        return false;
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, write_file_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, file);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress_cb);

    if (timeout_seconds > 0)
        curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeout_seconds);

    if (resume && existing > 0)
        curl_easy_setopt(curl, CURLOPT_RESUME_FROM_LARGE, existing);

    if (url.rfind("https://", 0) == 0) {
        if (!configureCurlCa(curl)) {
            fclose(file);
            curl_easy_cleanup(curl);
            return false;
        }
    }

    CURLcode res = curl_easy_perform(curl);

    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);

    curl_easy_cleanup(curl);
    fclose(file);

    if (res != CURLE_OK) {
        errortext(std::string("Download failed: ") + curl_easy_strerror(res));
        return false;
    }

    if (http_code < 200 || http_code >= 300) {
        errortext("HTTP error: " + std::to_string(http_code));
        return false;
    }

    infotext("Download complete: " + outPath.string());
    return true;
}

long long httpFileSize(const std::string& url)
{
    CURL* curl = curl_easy_init();
    if (!curl)
        return -1;

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);

    if (url.rfind("https://", 0) == 0) {
        if (!configureCurlCa(curl)) {
            curl_easy_cleanup(curl);
            return -1;
        }
    }

    curl_off_t size = -1;
    long http_code = 0;
    if (curl_easy_perform(curl) == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
        curl_easy_getinfo(curl, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &size);
    }
    curl_easy_cleanup(curl);
    return (http_code >= 200 && http_code < 300) ? (long long)size : -1;
}

double measurePingMs(const std::string& url)
{
    CURL* curl = curl_easy_init();
    if (!curl)
        return -1.0;

    double connectTime = -1.0;

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
    curl_easy_setopt(curl, CURLOPT_FRESH_CONNECT, 1L);
    curl_easy_setopt(curl, CURLOPT_FORBID_REUSE, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 5L);

    if (url.rfind("https://", 0) == 0) {
        if (!configureCurlCa(curl)) {
            curl_easy_cleanup(curl);
            return -1.0;
        }
    }

    CURLcode res = curl_easy_perform(curl);
    if (res == CURLE_OK)
        curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME, &connectTime);

    curl_easy_cleanup(curl);
    return connectTime >= 0.0 ? connectTime * 1000.0 : -1.0;
}