// signatur.inc - Signaturpruefung fuer --verify (Teil von Download-Cleaner.cpp, wird dort eingebunden).
// Updates laedt und prueft Duncan's Suite zentral; Tidy selbst sucht nicht mehr danach.
// Prueft die Signatur (ECDSA P-256 ueber SHA-256) mit dem einkompilierten oeffentlichen Schluessel.
// Nur wer den privaten Schluessel besitzt, kann gueltige Dateien signieren.
static bool VerifyUpdateSignature(const std::string& data, const std::string& sig) {
    if (sig.size() != 64) return false;
    BCRYPT_ALG_HANDLE sha = nullptr, ecc = nullptr;
    BCRYPT_KEY_HANDLE key = nullptr;
    UCHAR digest[32];
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&sha, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptHash(sha, nullptr, 0, (PUCHAR)data.data(), (ULONG)data.size(), digest, sizeof digest) == 0 &&
        BCryptOpenAlgorithmProvider(&ecc, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) == 0 &&
        BCryptImportKeyPair(ecc, nullptr, BCRYPT_ECCPUBLIC_BLOB, &key, (PUCHAR)kUpdatePublicKey, (ULONG)sizeof kUpdatePublicKey, 0) == 0 &&
        BCryptVerifySignature(key, nullptr, digest, sizeof digest, (PUCHAR)sig.data(), (ULONG)sig.size(), 0) == 0)
        ok = true;
    if (key) BCryptDestroyKey(key);
    if (ecc) BCryptCloseAlgorithmProvider(ecc, 0);
    if (sha) BCryptCloseAlgorithmProvider(sha, 0);
    return ok;
}

static std::wstring Utf8ToW(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    if (!w.empty() && w[0] == 0xFEFF) w.erase(0, 1);  // BOM
    return w;
}
