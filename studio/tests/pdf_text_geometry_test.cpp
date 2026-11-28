// PdfTextGeometryTest: exact text geometry from the own PDF reader (no external libraries).
//
// Every case builds a small PDF in memory whose expected word boxes follow from the font
// metrics, so the numbers below are computed by hand from the specification:
//   advance = (w0 * Tfs + Tc + Tw) * Th   and   Trm = [Tfs*Th 0 0 Tfs 0 Ts] x Tm x CTM.
//
// Modes:
//   PdfTextGeometryTest                    runs the cases (CTest)
//   PdfTextGeometryTest --dump <pdf> [n]   prints the word boxes of the first n pages as JSON
//                                          (used to compare against other readers by hand)

#include "../pdf/pdf_parser.hpp"
#include "../core/document_model.hpp"

#include <cmath>
#include <cstdio>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#endif

using namespace DocStudio;

namespace {

int g_checks = 0;
int g_fail = 0;

void Check(bool cond, const std::string& msg) {
    ++g_checks;
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_fail;
    }
}

// --- Minimal PDF writer for the cases ----------------------------------------------------------

std::string StreamObj(const std::string& dict, const std::string& data) {
    return "<< " + dict + " /Length " + std::to_string(data.size()) + " >>\nstream\n" + data + "\nendstream";
}

// Objects: 1 Catalog, 2 Pages, 3 Page, 4 page content, then `extra` as objects 5, 6, ...
std::vector<std::uint8_t> OnePagePdf(const std::string& content, const std::string& resources,
                                     const std::vector<std::string>& extra,
                                     double pageW = 612.0, double pageH = 792.0) {
    std::vector<std::string> objs;
    objs.push_back("<< /Type /Catalog /Pages 2 0 R >>");
    objs.push_back("<< /Type /Pages /Kids [3 0 R] /Count 1 >>");
    std::ostringstream page;
    page << "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 " << pageW << " " << pageH
         << "] /Resources << " << resources << " >> /Contents 4 0 R >>";
    objs.push_back(page.str());
    objs.push_back(StreamObj("", content));
    for (const auto& e : extra) objs.push_back(e);

    std::string out = "%PDF-1.7\n%\xE2\xE3\xCF\xD3\n";
    std::vector<std::size_t> offsets;
    for (std::size_t i = 0; i < objs.size(); ++i) {
        offsets.push_back(out.size());
        out += std::to_string(i + 1) + " 0 obj\n" + objs[i] + "\nendobj\n";
    }
    const std::size_t xref = out.size();
    out += "xref\n0 " + std::to_string(objs.size() + 1) + "\n0000000000 65535 f \n";
    for (std::size_t off : offsets) {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%010zu 00000 n \n", off);
        out += buf;
    }
    out += "trailer\n<< /Size " + std::to_string(objs.size() + 1) + " /Root 1 0 R >>\nstartxref\n" +
           std::to_string(xref) + "\n%%EOF\n";
    return std::vector<std::uint8_t>(out.begin(), out.end());
}

const std::string kHelvetica = "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>";

bool LoadPdf(const std::vector<std::uint8_t>& bytes, PdfDocument& doc, const std::string& label) {
    std::string err;
    const bool ok = doc.LoadFromBytes(bytes, &err);
    Check(ok && doc.PageCount() == 1, label + ": el PDF sintetico carga (" + err + ")");
    return ok && doc.PageCount() == 1;
}

const PdfTextRunBox* FindWord(const PdfPageInfo& page, const std::string& text) {
    for (const auto& b : page.textBoxes) {
        if (b.textUtf8 == text) return &b;
    }
    return nullptr;
}

std::string Fmt(double v) {
    std::ostringstream o;
    o << std::fixed << std::setprecision(3) << v;
    return o.str();
}

// Compares a word box against the expected box in user space (points, origin bottom-left).
void ExpectWord(const PdfPageInfo& page, const std::string& text,
                double x0, double x1, double y0, double y1,
                const std::string& label, double pageW = 612.0, double pageH = 792.0) {
    const PdfTextRunBox* b = FindWord(page, text);
    Check(b != nullptr, label + ": existe la palabra '" + text + "'");
    if (!b) return;
    const double gotX0 = b->rectNorm.x * pageW;
    const double gotX1 = (b->rectNorm.x + b->rectNorm.w) * pageW;
    const double gotY1 = (1.0 - b->rectNorm.y) * pageH;
    const double gotY0 = (1.0 - (b->rectNorm.y + b->rectNorm.h)) * pageH;
    const double tol = 0.02;  // points
    const bool ok = std::abs(gotX0 - x0) < tol && std::abs(gotX1 - x1) < tol &&
                    std::abs(gotY0 - y0) < tol && std::abs(gotY1 - y1) < tol;
    Check(ok, label + ": caja de '" + text + "' esperada [" + Fmt(x0) + ", " + Fmt(x1) + "] x [" +
              Fmt(y0) + ", " + Fmt(y1) + "], obtenida [" + Fmt(gotX0) + ", " + Fmt(gotX1) + "] x [" +
              Fmt(gotY0) + ", " + Fmt(gotY1) + "]");
}

// Helvetica (AFM): ascender 718, descender -207.
constexpr double kHelvAsc = 0.718;
constexpr double kHelvDesc = -0.207;

void CaseStandardFontWidths() {
    const std::string label = "Helvetica sin /Widths";
    PdfDocument doc;
    if (!LoadPdf(OnePagePdf("BT /F1 12 Tf 72 700 Td (Hello World) Tj ET", "/Font << /F1 5 0 R >>", { kHelvetica }), doc, label)) return;
    const auto& page = doc.PageAt(0);
    const double hello = (722 + 556 + 222 + 222 + 556) * 12.0 / 1000.0;  // H e l l o
    const double space = 278 * 12.0 / 1000.0;
    const double world = (944 + 556 + 333 + 222 + 556) * 12.0 / 1000.0;  // W o r l d
    ExpectWord(page, "Hello", 72.0, 72.0 + hello, 700.0 + kHelvDesc * 12, 700.0 + kHelvAsc * 12, label);
    ExpectWord(page, "World", 72.0 + hello + space, 72.0 + hello + space + world,
               700.0 + kHelvDesc * 12, 700.0 + kHelvAsc * 12, label);
    Check(page.extractedTextUtf8 == "Hello World", label + ": texto 'Hello World', obtenido '" + page.extractedTextUtf8 + "'");
    Check(page.textBoxes.size() == 2, label + ": una caja por palabra (2), obtenidas " + std::to_string(page.textBoxes.size()));
}

void CaseCtmScale() {
    const std::string label = "Matriz cm";
    PdfDocument doc;
    if (!LoadPdf(OnePagePdf("q 2 0 0 2 0 0 cm BT /F1 10 Tf 36 350 Td (Ab) Tj ET Q", "/Font << /F1 5 0 R >>", { kHelvetica }), doc, label)) return;
    const double width = (667 + 556) * 10.0 * 2.0 / 1000.0;
    ExpectWord(doc.PageAt(0), "Ab", 72.0, 72.0 + width, 700.0 + kHelvDesc * 20, 700.0 + kHelvAsc * 20, label);
}

void CaseTextStateParameters() {
    const std::string label = "Tm, Tc, Tw y Tz";
    PdfDocument doc;
    if (!LoadPdf(OnePagePdf("BT /F1 1 Tf 12 0 0 12 72 600 Tm 0.5 Tc 1 Tw 50 Tz (a b) Tj ET", "/Font << /F1 5 0 R >>", { kHelvetica }), doc, label)) return;
    const double glyphA = 0.556 * 0.5 * 12.0;                 // drawn width of 'a' (Th = 0.5)
    const double advA = (0.556 + 0.5) * 0.5 * 12.0;           // (w0 + Tc) * Th, scaled by Tm
    const double advSpace = (0.278 + 0.5 + 1.0) * 0.5 * 12.0; // (w0 + Tc + Tw) * Th
    const double bStart = 72.0 + advA + advSpace;
    ExpectWord(doc.PageAt(0), "a", 72.0, 72.0 + glyphA, 600.0 + kHelvDesc * 12, 600.0 + kHelvAsc * 12, label);
    ExpectWord(doc.PageAt(0), "b", bStart, bStart + glyphA, 600.0 + kHelvDesc * 12, 600.0 + kHelvAsc * 12, label);
}

void CaseTjKerning() {
    const std::string label = "TJ con ajustes";
    PdfDocument doc;
    if (!LoadPdf(OnePagePdf("BT /F1 10 Tf 72 500 Td [(W) 120 (ord) -500 (two)] TJ ET", "/Font << /F1 5 0 R >>", { kHelvetica }), doc, label)) return;
    const double afterW = 72.0 + 9.44 - 1.2;                   // W, then +120 moves back 1.2 pt
    const double wordEnd = afterW + (556 + 333 + 556) * 0.01;   // o r d
    const double twoStart = wordEnd + 5.0;                      // -500 moves forward 5 pt
    const double twoEnd = twoStart + (278 + 722 + 556) * 0.01;  // t w o
    ExpectWord(doc.PageAt(0), "Word", 72.0, wordEnd, 500.0 + kHelvDesc * 10, 500.0 + kHelvAsc * 10, label);
    ExpectWord(doc.PageAt(0), "two", twoStart, twoEnd, 500.0 + kHelvDesc * 10, 500.0 + kHelvAsc * 10, label);
    Check(doc.PageAt(0).extractedTextUtf8 == "Word two", label + ": texto 'Word two', obtenido '" + doc.PageAt(0).extractedTextUtf8 + "'");
}

void CaseLeading() {
    const std::string label = "TD y T*";
    PdfDocument doc;
    if (!LoadPdf(OnePagePdf("BT /F1 10 Tf 72 700 Td (L1) Tj 0 -14 TD (L2) Tj T* (L3) Tj ET", "/Font << /F1 5 0 R >>", { kHelvetica }), doc, label)) return;
    const double w = (556 + 556) * 0.01;  // L 1 / L 2 / L 3 (digits are 556 too)
    ExpectWord(doc.PageAt(0), "L2", 72.0, 72.0 + w, 686.0 + kHelvDesc * 10, 686.0 + kHelvAsc * 10, label);
    ExpectWord(doc.PageAt(0), "L3", 72.0, 72.0 + w, 672.0 + kHelvDesc * 10, 672.0 + kHelvAsc * 10, label);
    Check(doc.PageAt(0).extractedTextUtf8 == "L1\nL2\nL3", label + ": tres lineas, obtenido '" + doc.PageAt(0).extractedTextUtf8 + "'");
}

void CaseFormXObject() {
    const std::string label = "Form XObject";
    const std::string form = StreamObj(
        "/Type /XObject /Subtype /Form /BBox [0 0 612 792] /Matrix [1 0 0 1 100 0] /Resources << /Font << /F1 5 0 R >> >>",
        "BT /F1 10 Tf 0 0 Td (Form) Tj ET");
    PdfDocument doc;
    if (!LoadPdf(OnePagePdf("q 1 0 0 1 0 50 cm /X1 Do Q", "/XObject << /X1 6 0 R >>", { kHelvetica, form }), doc, label)) return;
    const double w = (611 + 556 + 333 + 833) * 0.01;  // F o r m
    ExpectWord(doc.PageAt(0), "Form", 100.0, 100.0 + w, 50.0 + kHelvDesc * 10, 50.0 + kHelvAsc * 10, label);
}

void CaseInlineImageIsSkipped() {
    const std::string label = "Imagen en linea";
    std::string content = "BI /W 4 /H 1 /BPC 8 /CS /G ID ";
    content += std::string("\x00Tj(", 4);
    content += "\nEI\nBT /F1 10 Tf 72 400 Td (After) Tj ET";
    PdfDocument doc;
    if (!LoadPdf(OnePagePdf(content, "/Font << /F1 5 0 R >>", { kHelvetica }), doc, label)) return;
    const double w = (667 + 278 + 278 + 556 + 333) * 0.01;  // A f t e r
    ExpectWord(doc.PageAt(0), "After", 72.0, 72.0 + w, 400.0 + kHelvDesc * 10, 400.0 + kHelvAsc * 10, label);
}

void CaseCompositeFont() {
    const std::string label = "Type0 Identity-H";
    const std::string type0 = "<< /Type /Font /Subtype /Type0 /BaseFont /TestCID /Encoding /Identity-H /DescendantFonts [6 0 R] /ToUnicode 7 0 R >>";
    const std::string cidFont = "<< /Type /Font /Subtype /CIDFontType2 /BaseFont /TestCID /CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> /DW 1000 /W [1 [500 600] 3 3 700] >>";
    const std::string cmap =
        "/CIDInit /ProcSet findresource begin 12 dict begin begincmap\n"
        "1 begincodespacerange <0000> <FFFF> endcodespacerange\n"
        "2 beginbfchar <0001> <0041> <0002> <0042> endbfchar\n"
        "1 beginbfrange <0003> <0003> <00660069> endbfrange\n"
        "endcmap CMapName currentdict /CMap defineresource pop end end";
    PdfDocument doc;
    if (!LoadPdf(OnePagePdf("BT /F1 12 Tf 72 300 Td <00010002> Tj ( ) Tj <0003> Tj ET", "/Font << /F1 5 0 R >>",
                            { type0, cidFont, StreamObj("", cmap) }), doc, label)) return;
    // A = 500 and B = 600 (from /W). "( )" is shorter than a 2-byte code: it is read as one
    // 1-byte code 0x20 (a space), and then code 3 maps to the ligature "fi" through a bfrange.
    ExpectWord(doc.PageAt(0), "AB", 72.0, 72.0 + 6.0 + 7.2, 300.0 + kHelvDesc * 12, 300.0 + kHelvAsc * 12, label);
    Check(doc.PageAt(0).extractedTextUtf8.find("fi") != std::string::npos,
          label + ": la ligadura de un bfrange de varios codigos sale como 'fi', texto '" + doc.PageAt(0).extractedTextUtf8 + "'");
}

void CaseDifferencesAndWidths() {
    const std::string label = "Differences y Widths";
    const std::string font = "<< /Type /Font /Subtype /Type1 /BaseFont /CMMI10 /FirstChar 65 /LastChar 66 /Widths [640 570] /Encoding << /Type /Encoding /Differences [65 /alpha /beta] >> >>";
    PdfDocument doc;
    if (!LoadPdf(OnePagePdf("BT /F1 10 Tf 72 200 Td (AB) Tj ET", "/Font << /F1 5 0 R >>", { font }), doc, label)) return;
    const std::string alphaBeta = "\xCE\xB1\xCE\xB2";
    Check(doc.PageAt(0).extractedTextUtf8 == alphaBeta, label + ": /alpha /beta salen como griegas");
    // No descriptor: CMMI10 falls back to serif metrics (Times-Roman: 683 / -217).
    ExpectWord(doc.PageAt(0), alphaBeta, 72.0, 72.0 + 6.4 + 5.7, 200.0 - 0.217 * 10, 200.0 + 0.683 * 10, label);
}

void CaseType1BuiltinEncoding() {
    const std::string label = "Codificacion dentro del programa Type 1";
    // No /Encoding in the PDF: the names come from the embedded font program (clear-text part).
    const std::string program =
        "%!PS-AdobeFont-1.0: StandardSymL\n/Encoding 256 array\n0 1 255 {1 index exch /.notdef put} for\n"
        "dup 68 /Delta put\ndup 97 /alpha put\nreadonly def\ncurrentfile eexec\n";
    std::string widths = "[612";
    for (int k = 69; k < 97; ++k) widths += " 0";
    widths += " 631]";
    const std::string font = "<< /Type /Font /Subtype /Type1 /BaseFont /ABCDEF+StandardSymL /FirstChar 68 /LastChar 97 /Widths " +
                             widths + " /FontDescriptor 6 0 R >>";
    const std::string descriptor = "<< /Type /FontDescriptor /FontName /ABCDEF+StandardSymL /Flags 4 /FontBBox [0 -200 1000 900] "
                                   "/Ascent 900 /Descent -200 /ItalicAngle 0 /StemV 80 /CapHeight 700 /FontFile 7 0 R >>";
    const std::string fontFile = StreamObj("/Length1 " + std::to_string(program.size()) + " /Length2 0 /Length3 0", program);
    PdfDocument doc;
    if (!LoadPdf(OnePagePdf("BT /F1 10 Tf 72 150 Td (Da) Tj ET", "/Font << /F1 5 0 R >>", { font, descriptor, fontFile }), doc, label)) return;
    const std::string deltaAlpha = "\xCE\x94\xCE\xB1";  // Δα
    Check(doc.PageAt(0).extractedTextUtf8 == deltaAlpha,
          label + ": 'Da' en StandardSymL sale como Delta alfa, obtenido '" + doc.PageAt(0).extractedTextUtf8 + "'");
    ExpectWord(doc.PageAt(0), deltaAlpha, 72.0, 72.0 + 6.12 + 6.31, 150.0 - 2.0, 150.0 + 9.0, label);
}

void CaseTeXAccentOverLetter() {
    const std::string label = "Tilde de TeX sobre la letra";
    // As TeX does it: "l", then the acute accent drawn over where the "a" goes, then "apiz".
    const double aStart = 72.0 + 2.22;                       // after "l" (222)
    const double accentX = aStart + (5.56 - 3.33) / 2.0;     // acute (333) centered on "a" (556)
    std::ostringstream content;
    content << std::fixed << std::setprecision(3)
            << "BT /F1 10 Tf 72 100 Td (l) Tj ET "
            << "BT /F1 10 Tf " << accentX << " 100 Td (\\264) Tj ET "
            << "BT /F1 10 Tf " << aStart << " 100 Td (apiz) Tj ET";
    PdfDocument doc;
    if (!LoadPdf(OnePagePdf(content.str(), "/Font << /F1 5 0 R >>", { kHelvetica }), doc, label)) return;
    const std::string lapiz = "l\xC3\xA1piz";  // lápiz
    Check(doc.PageAt(0).extractedTextUtf8 == lapiz,
          label + ": se lee 'lapiz' con tilde, obtenido '" + doc.PageAt(0).extractedTextUtf8 + "'");
    Check(FindWord(doc.PageAt(0), lapiz) != nullptr, label + ": una sola palabra con la letra compuesta");
}

void CaseSearchUsesWordBox() {
    const std::string label = "Busqueda del modelo";
    PdfDocument pdf;
    if (!LoadPdf(OnePagePdf("BT /F1 12 Tf 72 700 Td (Hello World) Tj ET", "/Font << /F1 5 0 R >>", { kHelvetica }), pdf, label)) return;
    DocumentModel model;
    std::string err;
    Check(pdf.PopulateDocumentModel(model, "sintetico.pdf", &err), label + ": el PDF entra al modelo (" + err + ")");
    const auto matches = model.SearchText("World");
    Check(!matches.empty() && matches.front().hasBox, label + ": la busqueda de 'World' trae caja");
    if (matches.empty() || !matches.front().hasBox) return;
    const DocRect& r = matches.front().boxNormalized;
    const double hello = (722 + 556 + 222 + 222 + 556) * 12.0 / 1000.0;
    const double expectedX0 = (72.0 + hello + 278 * 0.012) / 612.0;
    Check(std::abs(r.x - expectedX0) < 0.0005,
          label + ": la caja empieza en 'World', no en la linea entera (x=" + Fmt(r.x * 612.0) + " pt)");
}

#ifdef _WIN32
std::vector<std::wstring> WideArgs() {
    std::vector<std::wstring> out;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return out;
    for (int i = 0; i < argc; ++i) out.emplace_back(argv[i]);
    LocalFree(argv);
    return out;
}
#endif

std::string JsonEscape(const std::string& s) {
    std::string o;
    for (char ch : s) {
        const auto u = static_cast<unsigned char>(ch);
        if (ch == '"' || ch == '\\') { o.push_back('\\'); o.push_back(ch); }
        else if (u < 0x20u) { char b[8]; std::snprintf(b, sizeof(b), "\\u%04x", u); o += b; }
        else o.push_back(ch);
    }
    return o;
}

int DumpWords(const std::wstring& path, std::size_t maxPages) {
    PdfDocument doc;
    std::string err;
    if (!doc.LoadFromFile(path, &err)) {
        std::cerr << "No se pudo abrir el PDF: " << err << "\n";
        return 2;
    }
    const std::size_t n = (std::min)(maxPages, doc.PageCount());
    std::cout << "{\"pages\":[";
    for (std::size_t p = 0; p < n; ++p) {
        const auto& pg = doc.PageAt(p);
        const DocRect box = pg.hasCropBox ? pg.cropBox : pg.mediaBox;
        std::cout << (p ? "," : "") << "{\"index\":" << p << ",\"rotate\":" << pg.rotationDeg
                  << ",\"box\":[" << box.x << "," << box.y << "," << box.w << "," << box.h << "],\"words\":[";
        for (std::size_t i = 0; i < pg.textBoxes.size(); ++i) {
            const auto& b = pg.textBoxes[i];
            std::cout << (i ? "," : "") << "[\"" << JsonEscape(b.textUtf8) << "\"," << std::setprecision(7)
                      << b.rectNorm.x << "," << b.rectNorm.y << "," << b.rectNorm.w << "," << b.rectNorm.h << "]";
        }
        std::cout << "]}";
    }
    std::cout << "]}\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
#ifdef _WIN32
    const std::vector<std::wstring> wargs = WideArgs();
    if (wargs.size() >= 3 && wargs[1] == L"--dump") {
        const std::size_t pages = (wargs.size() >= 4) ? static_cast<std::size_t>(std::wcstoul(wargs[3].c_str(), nullptr, 10)) : 3u;
        return DumpWords(wargs[2], pages == 0 ? 3u : pages);
    }
#else
    if (argc >= 3 && std::string(argv[1]) == "--dump") {
        const std::string p = argv[2];
        return DumpWords(std::wstring(p.begin(), p.end()), argc >= 4 ? std::strtoul(argv[3], nullptr, 10) : 3u);
    }
#endif
    (void)argc;
    (void)argv;

    CaseStandardFontWidths();
    CaseCtmScale();
    CaseTextStateParameters();
    CaseTjKerning();
    CaseLeading();
    CaseFormXObject();
    CaseInlineImageIsSkipped();
    CaseCompositeFont();
    CaseDifferencesAndWidths();
    CaseType1BuiltinEncoding();
    CaseTeXAccentOverLetter();
    CaseSearchUsesWordBox();

    std::cout << "[PdfTextGeometryTest] checks=" << g_checks << " failed=" << g_fail << "\n";
    return g_fail == 0 ? 0 : 1;
}
