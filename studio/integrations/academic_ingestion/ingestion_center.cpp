#include "ingestion_center.hpp"
#include "../../core/cudoc_v2/cudoc_v2.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <random>
#include <regex>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#include <winhttp.h>
#endif

namespace DocStudio::AcademicIngestion {

namespace {

using json = nlohmann::json;

std::string ToLowerFold(const std::string& s) {
    // Lowercase ASCII + fold common Spanish UTF-8 accented letters for resilient matching
    std::string out;
    out.reserve(s.size());
    for (std::size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == 0xC3u && i + 1 < s.size()) {
            const unsigned char n = static_cast<unsigned char>(s[i + 1]);
            if (n == 0xA1u || n == 0x81u) { out.push_back('a'); ++i; continue; }
            if (n == 0xA9u || n == 0x89u) { out.push_back('e'); ++i; continue; }
            if (n == 0xADu || n == 0x8Du) { out.push_back('i'); ++i; continue; }
            if (n == 0xB3u || n == 0x93u) { out.push_back('o'); ++i; continue; }
            if (n == 0xBAu || n == 0x9Au || n == 0xBCu || n == 0x9Cu) { out.push_back('u'); ++i; continue; }
            if (n == 0xB1u || n == 0x91u) { out.push_back('n'); ++i; continue; }
        }
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    return out;
}

std::string Base64UrlEncode(const std::uint8_t* data, std::size_t len) {
    static constexpr char kTbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (std::size_t i = 0; i < len; i += 3) {
        const std::uint32_t b0 = data[i];
        const std::uint32_t b1 = (i + 1 < len) ? data[i + 1] : 0u;
        const std::uint32_t b2 = (i + 2 < len) ? data[i + 2] : 0u;
        const std::uint32_t v = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kTbl[(v >> 18) & 0x3Fu]);
        out.push_back(kTbl[(v >> 12) & 0x3Fu]);
        if (i + 1 < len) out.push_back(kTbl[(v >> 6) & 0x3Fu]);
        if (i + 2 < len) out.push_back(kTbl[v & 0x3Fu]);
    }
    return out;
}

std::vector<std::uint8_t> HexToBytes(const std::string& hex) {
    std::vector<std::uint8_t> out;
    out.reserve(hex.size() / 2);
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
        const auto byte = static_cast<std::uint8_t>(std::strtoul(hex.substr(i, 2).c_str(), nullptr, 16));
        out.push_back(byte);
    }
    return out;
}

bool ParseIsoYmd(const std::string& iso, int& y, int& m, int& d) {
    return std::sscanf(iso.c_str(), "%d-%d-%d", &y, &m, &d) == 3 && y >= 2000 && m >= 1 && m <= 12 && d >= 1 && d <= 31;
}

std::int64_t YmdToEpochDays(int y, int m, int d) {
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = m - 1;
    tm.tm_mday = d;
    tm.tm_hour = 12;
#ifdef _WIN32
    const std::time_t t = _mkgmtime(&tm);
#else
    const std::time_t t = timegm(&tm);
#endif
    return static_cast<std::int64_t>(t / 86400);
}

std::string AddDaysToIso(const std::string& iso, int addDays) {
    int y = 2026, m = 11, d = 28;
    if (!ParseIsoYmd(iso, y, m, d)) return iso;
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = m - 1;
    tm.tm_mday = d + addDays;
    tm.tm_hour = 12;
#ifdef _WIN32
    const std::time_t t = _mkgmtime(&tm);
    std::tm out{};
    gmtime_s(&out, &t);
#else
    const std::time_t t = timegm(&tm);
    std::tm out{};
    gmtime_r(&t, &out);
#endif
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", out.tm_year + 1900, out.tm_mon + 1, out.tm_mday);
    return buf;
}

int DayOfWeekFromIso(const std::string& iso) {
    int y = 2026, m = 11, d = 28;
    if (!ParseIsoYmd(iso, y, m, d)) return 0;
    std::tm tm{};
    tm.tm_year = y - 1900;
    tm.tm_mon = m - 1;
    tm.tm_mday = d;
    tm.tm_hour = 12;
#ifdef _WIN32
    const std::time_t t = _mkgmtime(&tm);
    std::tm out{};
    gmtime_s(&out, &t);
#else
    const std::time_t t = timegm(&tm);
    std::tm out{};
    gmtime_r(&t, &out);
#endif
    return out.tm_wday; // 0=Sun..6=Sat
}

int MonthNameToInt(const std::string& foldedWord) {
    if (foldedWord.rfind("ene", 0) == 0 || foldedWord.rfind("jan", 0) == 0) return 1;
    if (foldedWord.rfind("feb", 0) == 0) return 2;
    if (foldedWord.rfind("mar", 0) == 0) return 3;
    if (foldedWord.rfind("abr", 0) == 0 || foldedWord.rfind("apr", 0) == 0) return 4;
    if (foldedWord.rfind("may", 0) == 0) return 5;
    if (foldedWord.rfind("jun", 0) == 0) return 6;
    if (foldedWord.rfind("jul", 0) == 0) return 7;
    if (foldedWord.rfind("ago", 0) == 0 || foldedWord.rfind("aug", 0) == 0) return 8;
    if (foldedWord.rfind("sep", 0) == 0 || foldedWord.rfind("set", 0) == 0) return 9;
    if (foldedWord.rfind("oct", 0) == 0) return 10;
    if (foldedWord.rfind("nov", 0) == 0) return 11;
    if (foldedWord.rfind("dic", 0) == 0 || foldedWord.rfind("dec", 0) == 0) return 12;
    return 0;
}

std::string FormatIsoYmd(int y, int m, int d) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", y, m, d);
    return buf;
}

double ComputeEventPriority(const ImportantAcademicEvent& ev, const std::string& todayIso) {
    int ty = 2026, tm = 11, td = 28, ey = 2026, em = 11, ed = 28;
    double urgency = 50.0;
    if (ParseIsoYmd(todayIso, ty, tm, td) && ParseIsoYmd(ev.dueDateIsoUtf8, ey, em, ed)) {
        const std::int64_t diff = YmdToEpochDays(ey, em, ed) - YmdToEpochDays(ty, tm, td);
        if (diff <= 0) urgency = 100.0;
        else if (diff <= 2) urgency = 92.0;
        else if (diff <= 7) urgency = 76.0 - (diff - 2) * 3.0;
        else if (diff <= 21) urgency = 55.0 - (diff - 7) * 1.5;
        else urgency = 25.0;
    }
    const double weightBoost = std::clamp(ev.gradeWeightPct * 1.1, 0.0, 35.0);
    const double catBoost = (ev.categoryUtf8 == "Examen") ? 15.0 : ((ev.categoryUtf8 == "Proyecto") ? 10.0 : 4.0);
    const double progressRelief = std::clamp(ev.studyProgressPct * 0.25, 0.0, 25.0);
    return std::clamp(urgency * 0.65 + weightBoost + catBoost - progressRelief, 0.0, 100.0);
}

} // namespace

ConnectorSelection ResolveConnectorLayer(const ConnectorPolicy& policy) {
    const std::string p = ToLowerFold(policy.providerIdUtf8);
    if (p == "tec_digital") {
        return { ConnectorLayer::AuthenticatedEndpoint, IngestionSource::TecDigital,
                 "Cliente nativo academic/tec_digital (REST/GraphQL/TDA-TDS) con sesion del usuario." };
    }
    if (p == "outlook") {
        if (policy.oauthAllowedByTenant) {
            return { ConnectorLayer::OfficialApiOAuthPkce, IngestionSource::OutlookGraph,
                     "Microsoft Graph API con OAuth 2.0 PKCE en navegador del sistema." };
        }
        return { ConnectorLayer::LocalOsIntegration, IngestionSource::OutlookComLocal,
                 "Fallback automatico a Outlook COM local (tenant institucional restringe OAuth)." };
    }
    if (p == "teams") {
        if (policy.oauthAllowedByTenant) {
            return { ConnectorLayer::OfficialApiOAuthPkce, IngestionSource::TeamsGraph,
                     "Microsoft Graph Teams API con OAuth 2.0 PKCE." };
        }
        return { ConnectorLayer::LocalOsIntegration, IngestionSource::TeamsLocalFolder,
                 "Fallback automatico a carpeta sincronizada local de Teams/OneDrive." };
    }
    if (p == "onedrive") {
        if (policy.oauthAllowedByTenant) {
            return { ConnectorLayer::OfficialApiOAuthPkce, IngestionSource::OneDriveGraph,
                     "Microsoft Graph OneDrive API con OAuth 2.0 PKCE." };
        }
        return { ConnectorLayer::LocalOsIntegration, IngestionSource::OneDriveLocalFolder,
                 "Fallback a carpeta local de OneDrive con vigilancia de cambios." };
    }
    if (p == "gdrive") {
        if (policy.oauthAllowedByTenant) {
            return { ConnectorLayer::OfficialApiOAuthPkce, IngestionSource::GoogleDriveOAuth,
                     "Google Drive API v3 con OAuth 2.0 PKCE." };
        }
        if (policy.mcpBridgeConfigured) {
            return { ConnectorLayer::NativeMcpBridge, IngestionSource::GoogleDriveMcp,
                     "Cliente MCP nativo hacia MCP de Google." };
        }
        return { ConnectorLayer::LocalOsIntegration, IngestionSource::LocalDrop, "Bandeja local." };
    }
    if (p == "gmail") {
        if (policy.oauthAllowedByTenant) {
            return { ConnectorLayer::OfficialApiOAuthPkce, IngestionSource::GmailOAuth,
                     "Gmail API v1 con OAuth 2.0 PKCE." };
        }
        if (policy.mcpBridgeConfigured) {
            return { ConnectorLayer::NativeMcpBridge, IngestionSource::GmailMcp,
                     "Cliente MCP nativo hacia MCP de Google." };
        }
        return { ConnectorLayer::LocalOsIntegration, IngestionSource::LocalDrop, "Bandeja local." };
    }
    if (p == "whatsapp") {
        return { ConnectorLayer::LocalOsIntegration, IngestionSource::WhatsAppShareOrFolder,
                 "Share Sheet / carpeta vigilada de WhatsApp Desktop e importador de chats exportados (.zip/.txt)." };
    }
    return { ConnectorLayer::LocalOsIntegration, IngestionSource::LocalDrop, "Ingesta local directa." };
}

PkceAuthChallenge BuildOAuthPkceRequest(
    const std::string& authEndpointUtf8,
    const std::string& clientIdUtf8,
    const std::string& redirectUriUtf8,
    const std::string& scopeUtf8,
    const std::string& stateUtf8)
{
    PkceAuthChallenge out{};
    // Generate RFC 7636 CSPRNG code_verifier (32 cryptographically random bytes -> 43 Base64URL chars)
    std::uint8_t randBytes[32]{};
    bool csprngOk = false;
#ifdef _WIN32
    csprngOk = (BCryptGenRandom(nullptr, randBytes, static_cast<ULONG>(sizeof(randBytes)), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0);
#endif
    if (!csprngOk) {
        std::random_device rd;
        std::mt19937_64 gen(rd());
        for (std::size_t i = 0; i < 4u; ++i) {
            const std::uint64_t v = gen();
            std::memcpy(randBytes + i * 8u, &v, 8u);
        }
    }
    out.codeVerifier = Base64UrlEncode(randBytes, sizeof(randBytes));
    const std::string challengeHex = CudocV2Storage::ComputeSha256Hex(
        reinterpret_cast<const std::uint8_t*>(out.codeVerifier.data()), out.codeVerifier.size());
    const auto challengeBytes = HexToBytes(challengeHex);
    out.codeChallengeS256 = Base64UrlEncode(challengeBytes.data(), challengeBytes.size());

    std::ostringstream url;
    url << authEndpointUtf8
        << "?response_type=code"
        << "&client_id=" << clientIdUtf8
        << "&redirect_uri=" << redirectUriUtf8
        << "&scope=" << scopeUtf8
        << "&state=" << stateUtf8
        << "&code_challenge=" << out.codeChallengeS256
        << "&code_challenge_method=S256";
    out.authorizationUrlUtf8 = url.str();
    return out;
}

LiveHttpResponse FetchJsonWithBearerWinHttp(
    const std::string& httpsUrlUtf8,
    const std::string& bearerTokenUtf8,
    int timeoutMs)
{
    LiveHttpResponse resp{};
    if (httpsUrlUtf8.rfind("https://", 0) != 0) {
        resp.errorUtf8 = "Solo se permiten endpoints HTTPS cifrados.";
        return resp;
    }
    if (bearerTokenUtf8.empty()) {
        resp.errorUtf8 = "Token Bearer OAuth requerido.";
        return resp;
    }
    if (bearerTokenUtf8.find('\r') != std::string::npos || bearerTokenUtf8.find('\n') != std::string::npos) {
        resp.errorUtf8 = "Token Bearer invalido (caracteres de control).";
        return resp;
    }

#ifdef _WIN32
    auto toWide = [](const std::string& s) -> std::wstring {
        if (s.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
        if (n <= 0) return {};
        std::wstring out(static_cast<std::size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), n);
        return out;
    };

    const std::wstring wUrl = toWide(httpsUrlUtf8);
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256]{};
    wchar_t pathBuf[2048]{};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(hostBuf));
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(pathBuf));
    if (!WinHttpCrackUrl(wUrl.c_str(), static_cast<DWORD>(wUrl.size()), 0, &uc) ||
        uc.nScheme != INTERNET_SCHEME_HTTPS || uc.dwHostNameLength == 0) {
        resp.errorUtf8 = "URL HTTPS invalida.";
        return resp;
    }

    HINTERNET hSession = WinHttpOpen(L"CuadernU/2.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        resp.errorUtf8 = "WinHttpOpen fallo.";
        return resp;
    }
    const int to = (std::max)(1000, timeoutMs);
    WinHttpSetTimeouts(hSession, to, to, to, to);

    HINTERNET hConnect = WinHttpConnect(hSession, hostBuf, uc.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        resp.errorUtf8 = "WinHttpConnect fallo.";
        return resp;
    }

    HINTERNET hReq = WinHttpOpenRequest(
        hConnect, L"GET", pathBuf[0] ? pathBuf : L"/", nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hReq) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        resp.errorUtf8 = "WinHttpOpenRequest fallo.";
        return resp;
    }

    const std::wstring headers = L"Authorization: Bearer " + toWide(bearerTokenUtf8) + L"\r\nAccept: application/json\r\n";
    BOOL sent = WinHttpSendRequest(hReq, headers.c_str(), static_cast<DWORD>(headers.size()),
        WINHTTP_NO_REQUEST_DATA, 0, 0, 0);
    if (sent && WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD statusCode = 0;
        DWORD statusLen = sizeof(statusCode);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusLen, WINHTTP_NO_HEADER_INDEX);
        resp.statusCode = static_cast<int>(statusCode);

        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
            const DWORD want = (std::min<DWORD>)(avail, 16384u);
            std::string chunk(want, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(hReq, chunk.data(), want, &read) || read == 0) break;
            chunk.resize(read);
            if (resp.bodyUtf8.size() + chunk.size() <= 4u * 1024u * 1024u) {
                resp.bodyUtf8 += chunk;
            }
        }
        resp.ok = (resp.statusCode >= 200 && resp.statusCode < 300);
        if (!resp.ok) resp.errorUtf8 = "HTTP " + std::to_string(resp.statusCode);
    } else {
        resp.errorUtf8 = "Error de red o TLS en WinHTTP.";
    }

    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return resp;
#else
    (void)timeoutMs;
    resp.errorUtf8 = "WinHTTP solo disponible en Windows.";
    return resp;
#endif
}

std::string BuildGoogleMcpToolCallJson(const std::string& toolNameUtf8, const std::string& queryUtf8, int maxResults) {
    const json req = {
        { "jsonrpc", "2.0" },
        { "id", 1 },
        { "method", "tools/call" },
        { "params", {
            { "name", toolNameUtf8 },
            { "arguments", { { "query", queryUtf8 }, { "max_results", std::clamp(maxResults, 1, 100) } } }
        } }
    };
    return req.dump();
}

RawIncomingItem ParseEmlMessage(const std::string& rawEmlUtf8, IngestionSource source) {
    RawIncomingItem item{};
    item.source = source;
    std::istringstream iss(rawEmlUtf8);
    std::string line;
    bool inHeaders = true;
    std::ostringstream body;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (inHeaders) {
            if (line.empty()) {
                inHeaders = false;
                continue;
            }
            const auto colon = line.find(':');
            if (colon != std::string::npos) {
                const std::string key = ToLowerFold(line.substr(0, colon));
                std::string val = line.substr(colon + 1);
                while (!val.empty() && val.front() == ' ') val.erase(val.begin());
                if (key == "subject") item.titleOrSubjectUtf8 = val;
                else if (key == "from") item.senderUtf8 = val;
                else if (key == "message-id") item.externalIdUtf8 = val;
                else if (key == "date") item.receivedIsoDateUtf8 = val;
            }
        } else {
            body << line << "\n";
        }
    }
    item.bodyTextUtf8 = body.str();
    return item;
}

std::vector<RawIncomingItem> ParseWhatsAppExportTxt(const std::string& rawChatTxtUtf8, const std::string& chatNameUtf8) {
    std::vector<RawIncomingItem> out;
    // Linear-time O(N) parser supporting BOTH:
    //   Android: "28/11/2026, 10:15 - Sender: Msg"
    //   iOS:     "[28/11/2026, 10:20:05] Sender: Msg"
    // Zero std::regex backtracking!
    std::istringstream iss(rawChatTxtUtf8);
    std::string line;
    while (std::getline(iss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;

        bool matched = false;
        std::string dateStr, senderStr, bodyStr;

        if (line.front() == '[') {
            const std::size_t closeBr = line.find(']');
            if (closeBr != std::string::npos && closeBr > 8) {
                const std::string hdr = line.substr(1, closeBr - 1);
                const std::size_t comma = hdr.find(',');
                if (comma != std::string::npos && hdr.find('/') != std::string::npos) {
                    std::size_t restStart = closeBr + 1;
                    while (restStart < line.size() && line[restStart] == ' ') ++restStart;
                    const std::size_t colon = line.find(':', restStart);
                    if (colon != std::string::npos && colon > restStart) {
                        dateStr = hdr.substr(0, comma);
                        senderStr = line.substr(restStart, colon - restStart);
                        std::size_t bStart = colon + 1;
                        while (bStart < line.size() && line[bStart] == ' ') ++bStart;
                        bodyStr = line.substr(bStart);
                        matched = true;
                    }
                }
            }
        } else if (std::isdigit(static_cast<unsigned char>(line.front()))) {
            const std::size_t dash = line.find(" - ");
            const std::size_t comma = line.find(',');
            if (dash != std::string::npos && comma != std::string::npos && comma < dash) {
                const std::size_t senderStart = dash + 3;
                const std::size_t colon = line.find(':', senderStart);
                if (colon != std::string::npos && colon > senderStart) {
                    dateStr = line.substr(0, comma);
                    senderStr = line.substr(senderStart, colon - senderStart);
                    std::size_t bStart = colon + 1;
                    while (bStart < line.size() && line[bStart] == ' ') ++bStart;
                    bodyStr = line.substr(bStart);
                    matched = true;
                }
            }
        }

        if (matched) {
            RawIncomingItem item{};
            item.source = IngestionSource::WhatsAppExportChat;
            item.receivedIsoDateUtf8 = dateStr;
            item.senderUtf8 = senderStr;
            item.titleOrSubjectUtf8 = chatNameUtf8 + " - " + item.senderUtf8;
            item.bodyTextUtf8 = bodyStr;

            // Linear scan for attachment marker "<adjunto: ...>"
            const std::string lowBody = ToLowerFold(bodyStr);
            const std::size_t adjPos = lowBody.find("<adjunto:");
            if (adjPos != std::string::npos) {
                const std::size_t endGt = bodyStr.find('>', adjPos);
                if (endGt != std::string::npos && endGt > adjPos + 9) {
                    std::string fname = bodyStr.substr(adjPos + 9, endGt - (adjPos + 9));
                    while (!fname.empty() && fname.front() == ' ') fname.erase(fname.begin());
                    if (!fname.empty()) {
                        RawIncomingAttachment att{};
                        att.filenameUtf8 = fname;
                        const std::string low = ToLowerFold(fname);
                        if (low.ends_with(".pdf")) att.mimeTypeUtf8 = "application/pdf";
                        else if (low.ends_with(".pptx")) att.mimeTypeUtf8 = "application/vnd.openxmlformats-officedocument.presentationml.presentation";
                        else if (low.ends_with(".docx")) att.mimeTypeUtf8 = "application/vnd.openxmlformats-officedocument.wordprocessingml.document";
                        else if (low.ends_with(".opus") || low.ends_with(".ogg")) att.mimeTypeUtf8 = "audio/ogg";
                        else att.mimeTypeUtf8 = "image/jpeg";
                        item.attachments.push_back(std::move(att));
                    }
                }
            }
            out.push_back(std::move(item));
        } else if (!out.empty()) {
            out.back().bodyTextUtf8 += "\n" + line;
        }
    }
    return out;
}

// ============================================================================
// AcademicIngestionCenter
// ============================================================================

AcademicIngestionCenter::AcademicIngestionCenter() {
    rules_.push_back({ "rule_slides", "*", ".pptx", "", "", "Diapositivas", "#diapositivas" });
    rules_.push_back({ "rule_practicas", "*", ".pdf", "practica", "", "Practicas", "#examen" });
    rules_.push_back({ "rule_pizarra", "*", ".jpg", "pizarra", "", "Pizarras", "#pizarra" });
}

void AcademicIngestionCenter::AddRoutingRule(RoutingRule rule) {
    if (rule.ruleIdUtf8.empty()) rule.ruleIdUtf8 = "rule_" + std::to_string(rules_.size() + 1u);
    rules_.push_back(std::move(rule));
}

std::string AcademicIngestionCenter::DetectCourseCode(const std::string& textUtf8) {
    // 1. Explicit TEC course code pattern like FI2103, FI-2103, FI2103_guia.pdf, MA1103, EL-3307
    static const std::regex kCodeRe(R"((?:^|[^A-Za-z0-9])([A-Za-z]{2,3})[-_ ]?(\d{4})(?:$|[^A-Za-z0-9]))");
    std::smatch m;
    if (std::regex_search(textUtf8, m, kCodeRe)) {
        std::string code = m[1].str() + m[2].str();
        for (char& c : code) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        return code;
    }

    // 2. Semantic course names in Spanish/English
    const std::string low = ToLowerFold(textUtf8);
    if (low.find("fisica iii") != std::string::npos || low.find("fisica 3") != std::string::npos ||
        low.find("termodinamica") != std::string::npos || low.find("hidrostatica") != std::string::npos ||
        low.find("ondas") != std::string::npos || low.find("resorte") != std::string::npos) {
        return "FI2103";
    }
    if (low.find("fisica ii") != std::string::npos || low.find("fisica 2") != std::string::npos ||
        low.find("electromagnetismo") != std::string::npos || low.find("ley de gauss") != std::string::npos) {
        return "FI1204";
    }
    if (low.find("circuitos") != std::string::npos || low.find("thevenin") != std::string::npos ||
        low.find("kirchhoff") != std::string::npos || low.find("corriente continua") != std::string::npos) {
        return "EL2113";
    }
    if (low.find("calculo") != std::string::npos || low.find("algebra lineal") != std::string::npos ||
        low.find("integrales") != std::string::npos || low.find("autovalores") != std::string::npos) {
        return "MA1103";
    }
    return "GENERAL";
}

std::string AcademicIngestionCenter::DetectCategory(const std::string& textUtf8, const std::string& filenameUtf8) {
    const std::string low = ToLowerFold(textUtf8 + " " + filenameUtf8);
    if (low.find("parcial") != std::string::npos || low.find("examen") != std::string::npos ||
        low.find("reposicion") != std::string::npos || low.find("ordinario") != std::string::npos) {
        return "Examen";
    }
    if (low.find("quiz") != std::string::npos || low.find("prueba corta") != std::string::npos) return "Quiz";
    if (low.find("laboratorio") != std::string::npos || low.find("informe de lab") != std::string::npos) return "Laboratorio";
    if (low.find("proyecto") != std::string::npos) return "Proyecto";
    if (low.find("tarea") != std::string::npos || low.find("entrega") != std::string::npos || low.find("asignacion") != std::string::npos) return "Tarea";
    if (low.find("practica") != std::string::npos || low.find("folleto") != std::string::npos || low.find("ejercicios") != std::string::npos) return "Practica";
    if (low.find("pizarra") != std::string::npos || low.find("foto") != std::string::npos) return "Pizarra";
    if (low.find(".pptx") != std::string::npos || low.find("diapositiva") != std::string::npos || low.find("presentacion") != std::string::npos) return "Diapositivas";
    return "Aviso";
}

std::vector<ImportantAcademicEvent> AcademicIngestionCenter::ExtractImportantEventsFromText(
    const std::string& titleUtf8,
    const std::string& bodyUtf8,
    const std::string& detectedCourseUtf8,
    IngestionSource source,
    const std::string& referenceTodayIso)
{
    std::vector<ImportantAcademicEvent> out;
    const std::string full = titleUtf8 + "\n" + bodyUtf8;
    const std::string folded = ToLowerFold(full);

    int refY = 2026, refM = 11, refD = 28;
    (void)ParseIsoYmd(referenceTodayIso, refY, refM, refD);

    std::string foundDateIso;
    std::string excerpt;

    // Pattern 1: ISO YYYY-MM-DD
    {
        static const std::regex kIsoRe(R"(\b(20\d{2})-(\d{1,2})-(\d{1,2})\b)");
        std::smatch m;
        if (std::regex_search(folded, m, kIsoRe)) {
            const int y = std::stoi(m[1].str()), mo = std::stoi(m[2].str()), d = std::stoi(m[3].str());
            if (mo >= 1 && mo <= 12 && d >= 1 && d <= 31) {
                foundDateIso = FormatIsoYmd(y, mo, d);
                excerpt = m[0].str();
            }
        }
    }

    // Pattern 2: DD/MM/YYYY or DD-MM-YYYY
    if (foundDateIso.empty()) {
        static const std::regex kDmyRe(R"(\b(\d{1,2})[/\-](\d{1,2})[/\-](20\d{2})\b)");
        std::smatch m;
        if (std::regex_search(folded, m, kDmyRe)) {
            const int d = std::stoi(m[1].str()), mo = std::stoi(m[2].str()), y = std::stoi(m[3].str());
            if (mo >= 1 && mo <= 12 && d >= 1 && d <= 31) {
                foundDateIso = FormatIsoYmd(y, mo, d);
                excerpt = m[0].str();
            }
        }
    }

    // Pattern 3: Spanish/English "14 de agosto [de 2026]" or "5 dic"
    if (foundDateIso.empty()) {
        static const std::regex kSpMonthRe(
            R"(\b(\d{1,2})\s+(?:de\s+)?(enero|febrero|marzo|abril|mayo|junio|julio|agosto|septiembre|setiembre|octubre|noviembre|diciembre|ene|feb|mar|abr|may|jun|jul|ago|sep|set|oct|nov|dic)(?:\s+(?:de\s+)?(20\d{2}))?\b)");
        std::smatch m;
        if (std::regex_search(folded, m, kSpMonthRe)) {
            const int d = std::stoi(m[1].str());
            const int mo = MonthNameToInt(m[2].str());
            const int y = m[3].matched ? std::stoi(m[3].str()) : refY;
            if (mo >= 1 && mo <= 12 && d >= 1 && d <= 31) {
                foundDateIso = FormatIsoYmd(y, mo, d);
                excerpt = m[0].str();
            }
        }
    }

    // Pattern 4: Relative Spanish expressions ("manana", "pasado manana", "proximo lunes/martes/.../viernes")
    if (foundDateIso.empty()) {
        if (folded.find("pasado manana") != std::string::npos) {
            foundDateIso = AddDaysToIso(referenceTodayIso, 2);
            excerpt = "pasado manana";
        } else if (folded.find("manana") != std::string::npos) {
            foundDateIso = AddDaysToIso(referenceTodayIso, 1);
            excerpt = "manana";
        } else {
            static const std::pair<const char*, int> kDays[] = {
                { "domingo", 0 }, { "lunes", 1 }, { "martes", 2 }, { "miercoles", 3 },
                { "jueves", 4 }, { "viernes", 5 }, { "sabado", 6 }
            };
            for (const auto& [name, targetWday] : kDays) {
                const std::string p1 = std::string("proximo ") + name;
                const std::string p2 = std::string("el ") + name;
                const std::string p3 = std::string("este ") + name;
                if (folded.find(p1) != std::string::npos || folded.find(p2) != std::string::npos || folded.find(p3) != std::string::npos) {
                    const int curWday = DayOfWeekFromIso(referenceTodayIso);
                    int delta = (targetWday - curWday + 7) % 7;
                    if (delta == 0) delta = 7;
                    foundDateIso = AddDaysToIso(referenceTodayIso, delta);
                    excerpt = name;
                    break;
                }
            }
        }
    }

    // ZERO HALLUCINATION GUARANTEE: if no date exists in the message, NEVER invent one!
    if (foundDateIso.empty()) return out;

    // Extract optional time (e.g. "7:00 pm", "14:30", "11:59 p.m.")
    std::string timeHhMm;
    {
        static const std::regex kTimeRe(R"(\b(\d{1,2}):(\d{2})\s*(a\.?m\.?|p\.?m\.?)?\b)");
        std::smatch tm;
        if (std::regex_search(folded, tm, kTimeRe)) {
            int hh = std::stoi(tm[1].str());
            const int mm = std::stoi(tm[2].str());
            if (tm[3].matched) {
                const std::string ampm = tm[3].str();
                if (ampm[0] == 'p' && hh < 12) hh += 12;
                if (ampm[0] == 'a' && hh == 12) hh = 0;
            }
            if (hh >= 0 && hh <= 23 && mm >= 0 && mm <= 59) {
                char tbuf[8]{};
                std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d", hh, mm);
                timeHhMm = tbuf;
            }
        }
    }

    // Extract optional grade weight ("20%", "15 %", "valor 25%")
    double weightPct = 0.0;
    {
        static const std::regex kWeightRe(R"(\b(\d{1,2}(?:\.\d+)?)\s*%)");
        std::smatch wm;
        if (std::regex_search(folded, wm, kWeightRe)) {
            weightPct = std::clamp(std::stod(wm[1].str()), 0.0, 100.0);
        }
    }

    // Extract optional classroom or meeting link
    std::string location;
    {
        static const std::regex kUrlRe(R"(https?://[^\s<>"]+)");
        static const std::regex kAulaRe(R"(\b(?:aula|salon|lab)\s+([A-Za-z0-9\-]+))", std::regex::icase);
        std::smatch lm;
        if (std::regex_search(full, lm, kUrlRe)) location = lm[0].str();
        else if (std::regex_search(full, lm, kAulaRe)) location = lm[0].str();
    }

    ImportantAcademicEvent ev{};
    ev.titleUtf8 = titleUtf8.empty() ? "Evento academico" : titleUtf8;
    ev.courseCodeUtf8 = detectedCourseUtf8.empty() ? DetectCourseCode(full) : detectedCourseUtf8;
    ev.categoryUtf8 = DetectCategory(full);
    ev.dueDateIsoUtf8 = foundDateIso;
    ev.dueTimeHhMmUtf8 = timeHhMm;
    ev.locationOrLinkUtf8 = location;
    ev.gradeWeightPct = weightPct;
    ev.source = source;
    ev.sourceExcerptUtf8 = excerpt;
    ev.priorityScore = ComputeEventPriority(ev, referenceTodayIso);
    out.push_back(std::move(ev));
    return out;
}

OrganizedInboxItem AcademicIngestionCenter::IngestItem(const RawIncomingItem& item, const std::string& referenceTodayIso) {
    OrganizedInboxItem org{};
    org.itemIdUtf8 = "ing_" + std::to_string(nextItemSeq_++);
    org.source = item.source;
    org.titleUtf8 = item.titleOrSubjectUtf8.empty() ? "Material recibido" : item.titleOrSubjectUtf8;
    org.summaryExcerptUtf8 = item.bodyTextUtf8.substr(0, (std::min<std::size_t>)(item.bodyTextUtf8.size(), 180u));

    std::string combinedText = item.titleOrSubjectUtf8 + " " + item.bodyTextUtf8 + " " + item.senderUtf8;
    std::string firstAttName;
    for (const auto& att : item.attachments) {
        if (firstAttName.empty()) firstAttName = att.filenameUtf8;
        combinedText += " " + att.filenameUtf8;
        ++totalAttachmentsSeen_;

        // Deduplicate attachment binary by exact SHA-256 hash across all connectors!
        const std::vector<std::uint8_t> hashInput = att.bytes.empty()
            ? std::vector<std::uint8_t>(att.filenameUtf8.begin(), att.filenameUtf8.end())
            : att.bytes;
        const std::string sha = CudocV2Storage::ComputeSha256Hex(hashInput.data(), hashInput.size());
        org.attachmentSha256s.push_back(sha);

        auto it = blobs_.find(sha);
        if (it != blobs_.end()) {
            ++duplicateBlobsSkipped_;
            org.wasDuplicateAttachment = true;
            if (std::find(it->second.provenanceSources.begin(), it->second.provenanceSources.end(), item.source) == it->second.provenanceSources.end()) {
                it->second.provenanceSources.push_back(item.source);
            }
        } else {
            StoredAttachmentRecord rec{};
            rec.sha256Hex = sha;
            rec.filenameUtf8 = att.filenameUtf8;
            rec.mimeTypeUtf8 = att.mimeTypeUtf8;
            rec.sizeBytes = att.bytes.size();
            rec.provenanceSources.push_back(item.source);
            blobs_.emplace(sha, std::move(rec));
            if (!att.bytes.empty()) blobPayloads_.emplace(sha, att.bytes);
        }
    }

    org.detectedCourseCodeUtf8 = DetectCourseCode(combinedText);
    org.detectedCategoryUtf8 = DetectCategory(combinedText, firstAttName);
    org.targetNotebookUtf8 = (org.detectedCourseCodeUtf8 == "GENERAL") ? "Bandeja Academica" : ("Cuaderno " + org.detectedCourseCodeUtf8);
    org.targetSectionUtf8 = org.detectedCategoryUtf8;

    // Apply user/agent routing rules
    const std::string lowCombined = ToLowerFold(combinedText);
    const std::string lowFname = ToLowerFold(firstAttName);
    for (const auto& r : rules_) {
        const bool courseOk = (r.courseCodeFilterUtf8.empty() || r.courseCodeFilterUtf8 == "*" ||
                               ToLowerFold(r.courseCodeFilterUtf8) == ToLowerFold(org.detectedCourseCodeUtf8));
        const bool extOk = (r.extensionFilterUtf8.empty() || r.extensionFilterUtf8 == "*" ||
                            (!lowFname.empty() && lowFname.ends_with(ToLowerFold(r.extensionFilterUtf8))));
        const bool kwOk = (r.keywordFilterUtf8.empty() || lowCombined.find(ToLowerFold(r.keywordFilterUtf8)) != std::string::npos);
        if (courseOk && extOk && kwOk) {
            if (!r.targetNotebookUtf8.empty()) org.targetNotebookUtf8 = r.targetNotebookUtf8;
            if (!r.targetSectionUtf8.empty()) org.targetSectionUtf8 = r.targetSectionUtf8;
            if (!r.applyTagUtf8.empty() &&
                std::find(org.appliedTags.begin(), org.appliedTags.end(), r.applyTagUtf8) == org.appliedTags.end()) {
                org.appliedTags.push_back(r.applyTagUtf8);
            }
        }
    }

    // Extract zero-hallucination important events
    auto extracted = ExtractImportantEventsFromText(
        org.titleUtf8, item.bodyTextUtf8, org.detectedCourseCodeUtf8, item.source, referenceTodayIso);
    for (auto& ev : extracted) {
        ev.eventIdUtf8 = "evt_" + std::to_string(nextEventSeq_++);
        ev.associatedAssetShas = org.attachmentSha256s;
        events_.push_back(std::move(ev));
    }

    inbox_.push_back(org);
    return org;
}

std::size_t AcademicIngestionCenter::ScanWatchedDirectory(
    const std::filesystem::path& dir,
    IngestionSource source,
    const std::string& referenceTodayIso)
{
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec) || !std::filesystem::is_directory(dir, ec)) return 0;
    std::size_t count = 0;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::ifstream ifs(entry.path(), std::ios::binary);
        if (!ifs.is_open()) continue;
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        const std::string fname = entry.path().filename().string();
        const std::string lowExt = ToLowerFold(entry.path().extension().string());

        if (lowExt == ".eml") {
            const auto emlItem = ParseEmlMessage(std::string(bytes.begin(), bytes.end()), source);
            IngestItem(emlItem, referenceTodayIso);
            ++count;
        } else if (lowExt == ".txt" && source == IngestionSource::WhatsAppExportChat) {
            const auto msgs = ParseWhatsAppExportTxt(std::string(bytes.begin(), bytes.end()), entry.path().stem().string());
            for (const auto& msg : msgs) {
                IngestItem(msg, referenceTodayIso);
                ++count;
            }
        } else {
            RawIncomingItem ri{};
            ri.source = source;
            ri.titleOrSubjectUtf8 = fname;
            ri.attachments.push_back({ fname, "application/octet-stream", std::move(bytes) });
            IngestItem(ri, referenceTodayIso);
            ++count;
        }
    }
    return count;
}

bool AcademicIngestionCenter::ArchiveInboxItem(const std::string& itemIdUtf8) {
    for (auto& it : inbox_) {
        if (it.itemIdUtf8 == itemIdUtf8) {
            it.archived = true;
            return true;
        }
    }
    return false;
}

bool AcademicIngestionCenter::PostponeEvent(const std::string& eventIdUtf8, int addDays) {
    for (auto& ev : events_) {
        if (ev.eventIdUtf8 == eventIdUtf8) {
            ev.dueDateIsoUtf8 = AddDaysToIso(ev.dueDateIsoUtf8, addDays);
            ev.postponed = true;
            return true;
        }
    }
    return false;
}

std::string AcademicIngestionCenter::AddManualEvent(ImportantAcademicEvent ev, const std::string& referenceTodayIso) {
    if (ev.eventIdUtf8.empty()) ev.eventIdUtf8 = "evt_" + std::to_string(nextEventSeq_++);
    ev.priorityScore = ComputeEventPriority(ev, referenceTodayIso);
    const std::string id = ev.eventIdUtf8;
    events_.push_back(std::move(ev));
    return id;
}

std::vector<EventConflictWarning> AcademicIngestionCenter::DetectConflictsAndRescore(
    const std::string& referenceTodayIso,
    int windowDays)
{
    for (auto& ev : events_) {
        ev.priorityScore = ComputeEventPriority(ev, referenceTodayIso);
    }

    // Sort indices by due date
    struct DatedEv { std::int64_t day; std::size_t idx; };
    std::vector<DatedEv> dated;
    for (std::size_t i = 0; i < events_.size(); ++i) {
        int y = 0, m = 0, d = 0;
        if (ParseIsoYmd(events_[i].dueDateIsoUtf8, y, m, d)) {
            dated.push_back({ YmdToEpochDays(y, m, d), i });
        }
    }
    std::sort(dated.begin(), dated.end(), [](const DatedEv& a, const DatedEv& b) { return a.day < b.day; });

    std::vector<EventConflictWarning> warnings;
    const int win = (std::max)(1, windowDays);
    for (std::size_t i = 0; i < dated.size(); ++i) {
        std::vector<std::string> cluster = { events_[dated[i].idx].eventIdUtf8 };
        for (std::size_t j = i + 1; j < dated.size() && (dated[j].day - dated[i].day) <= win; ++j) {
            cluster.push_back(events_[dated[j].idx].eventIdUtf8);
        }
        if (cluster.size() >= 2u) {
            const std::size_t clusterLen = cluster.size();
            EventConflictWarning w{};
            w.weekLabelUtf8 = events_[dated[i].idx].dueDateIsoUtf8;
            w.conflictingEventIds = std::move(cluster);
            w.recommendationUtf8 = "Choque detectado (" + std::to_string(clusterLen) +
                " entregas/examenes en " + std::to_string(win) + " dias). Adelantar bloques de estudio 4 dias antes.";
            warnings.push_back(std::move(w));
            i += clusterLen - 1u;
        }
    }
    return warnings;
}

std::string AcademicIngestionCenter::ExportIcsCalendar() const {
    std::ostringstream oss;
    oss << "BEGIN:VCALENDAR\r\n"
        << "VERSION:2.0\r\n"
        << "PRODID:-//CuadernU//Sistema Inteligente de Eventos//ES\r\n";
    for (const auto& ev : events_) {
        int y = 0, m = 0, d = 0;
        if (!ParseIsoYmd(ev.dueDateIsoUtf8, y, m, d)) continue;
        char dtStart[32]{};
        if (ev.dueTimeHhMmUtf8.size() == 5) {
            int hh = 0, mm = 0;
            std::sscanf(ev.dueTimeHhMmUtf8.c_str(), "%d:%d", &hh, &mm);
            std::snprintf(dtStart, sizeof(dtStart), "%04d%02d%02dT%02d%02d00", y, m, d, hh, mm);
        } else {
            std::snprintf(dtStart, sizeof(dtStart), "%04d%02d%02dT080000", y, m, d);
        }
        oss << "BEGIN:VEVENT\r\n"
            << "UID:" << ev.eventIdUtf8 << "@cuadernu.local\r\n"
            << "DTSTART:" << dtStart << "\r\n"
            << "SUMMARY:[" << ev.courseCodeUtf8 << "] " << ev.titleUtf8 << "\r\n"
            << "DESCRIPTION:Categoria=" << ev.categoryUtf8 << " | Peso=" << ev.gradeWeightPct
            << "% | Fuente=" << ev.sourceExcerptUtf8 << "\r\n";
        if (!ev.locationOrLinkUtf8.empty()) oss << "LOCATION:" << ev.locationOrLinkUtf8 << "\r\n";
        oss << "END:VEVENT\r\n";
    }
    oss << "END:VCALENDAR\r\n";
    return oss.str();
}

bool AcademicIngestionCenter::MaterializeItemIntoDocument(
    const std::string& itemIdUtf8,
    DocumentModel& doc,
    bool slideWithSideNotesMargin) const
{
    const OrganizedInboxItem* found = nullptr;
    for (const auto& it : inbox_) {
        if (it.itemIdUtf8 == itemIdUtf8) { found = &it; break; }
    }
    if (!found) return false;

    PageModel pg{};
    pg.pageId = doc.AllocatePageId();
    // Landscape wide slide + side notes margin (e.g. 960 x 540) or standard A4
    pg.widthPt = slideWithSideNotesMargin ? 960.0 : 595.276;
    pg.heightPt = slideWithSideNotesMargin ? 540.0 : 841.890;
    pg.background = PaperPattern::Dots;
    pg.pageTitleUtf8 = found->titleUtf8;
    pg.sectionNameUtf8 = found->targetSectionUtf8;

    AnnotationObject header{};
    header.id = doc.AllocateObjectId();
    header.zOrder = doc.AllocateZOrder();
    header.kind = ObjectKind::TextBox;
    header.textUtf8 = "[" + found->detectedCourseCodeUtf8 + " - " + found->detectedCategoryUtf8 + "] " + found->titleUtf8;
    header.bold = true;
    header.bounds = { 32.0, 24.0, slideWithSideNotesMargin ? 560.0 : 520.0, 42.0 };
    header.tags = found->appliedTags;
    pg.objects.push_back(std::move(header));

    if (!found->summaryExcerptUtf8.empty()) {
        AnnotationObject body{};
        body.id = doc.AllocateObjectId();
        body.zOrder = doc.AllocateZOrder();
        body.kind = ObjectKind::TextBox;
        body.textUtf8 = found->summaryExcerptUtf8;
        body.bounds = { 32.0, 76.0, slideWithSideNotesMargin ? 560.0 : 520.0, 220.0 };
        pg.objects.push_back(std::move(body));
    }

    // Reserve dedicated side-notes column on right when slideWithSideNotesMargin == true
    if (slideWithSideNotesMargin) {
        AnnotationObject notesArea{};
        notesArea.id = doc.AllocateObjectId();
        notesArea.zOrder = doc.AllocateZOrder();
        notesArea.kind = ObjectKind::TextBox;
        notesArea.textUtf8 = "Apuntes del estudiante:";
        notesArea.bounds = { 620.0, 24.0, 310.0, 490.0 };
        pg.objects.push_back(std::move(notesArea));
    }

    for (const auto& sha : found->attachmentSha256s) {
        auto bit = blobPayloads_.find(sha);
        if (bit != blobPayloads_.end()) {
            doc.SetNamedAsset("sha256:" + sha, bit->second);
        }
    }

    doc.MutablePages().push_back(std::move(pg));
    doc.RebuildLayout();
    doc.SetDirty(true);
    return true;
}

} // namespace DocStudio::AcademicIngestion
