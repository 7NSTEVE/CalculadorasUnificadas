#include "crdt_sync_engine.hpp"

#include <algorithm>
#include <fstream>
#include <functional>
#include <iomanip>
#include <sstream>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace DocStudio::CrdtSync {

namespace {

std::string Fnv1a64Hex(const std::string& data) {
    std::uint64_t h = 14695981039346656037ULL;
    for (unsigned char c : data) {
        h ^= static_cast<std::uint64_t>(c);
        h *= 1099511628211ULL;
    }
    std::ostringstream oss;
    oss << std::hex << std::setfill('0') << std::setw(16) << h;
    return oss.str();
}

} // namespace

CrdtNotebookReplica::CrdtNotebookReplica(std::string replicaId, std::string notebookId)
    : replicaId_(std::move(replicaId)), notebookId_(std::move(notebookId)) {
    if (replicaId_.empty()) replicaId_ = "replica_local";
    if (notebookId_.empty()) notebookId_ = "nb_default";
}

void CrdtNotebookReplica::EnableE2EE(std::string passphraseUtf8) {
    if (passphraseUtf8.empty()) return;
    e2eeEnabled_ = true;
    e2eePassphraseUtf8_ = std::move(passphraseUtf8);
    // Security invariant: E2EE notebooks cannot be opened in the public web viewer
    for (auto& link : shareLinks_) {
        link.webViewerAllowed = false;
    }
}

void CrdtNotebookReplica::DisableE2EE() {
    e2eeEnabled_ = false;
    e2eePassphraseUtf8_.clear();
}

CrdtOp CrdtNotebookReplica::MintLocalOp(
    CrdtOpKind kind,
    std::string targetId,
    std::string parentId,
    std::string propKey,
    std::string payload)
{
    ++localLamport_;
    ++localSeq_;
    CrdtOp op{};
    op.seq = localSeq_;
    op.opId = replicaId_ + ":" + std::to_string(localSeq_);
    op.ts = { localLamport_, replicaId_ };
    op.kind = kind;
    op.targetId = std::move(targetId);
    op.parentId = std::move(parentId);
    op.propKey = std::move(propKey);
    op.payloadUtf8 = std::move(payload);
    ApplyOpInternal(op);
    return op;
}

CrdtOp CrdtNotebookReplica::InsertPageAfter(const std::string& pageId, const std::string& afterPageId) {
    return MintLocalOp(CrdtOpKind::InsertPage, pageId, afterPageId.empty() ? "ROOT" : afterPageId, "", "");
}

CrdtOp CrdtNotebookReplica::DeletePage(const std::string& pageId) {
    return MintLocalOp(CrdtOpKind::DeletePage, pageId, "", "", "");
}

CrdtOp CrdtNotebookReplica::AddImmutableStroke(
    const std::string& pageId,
    const std::string& strokeId,
    const std::string& strokePayloadJson)
{
    return MintLocalOp(CrdtOpKind::AddImmutableStroke, strokeId, pageId, "", strokePayloadJson);
}

CrdtOp CrdtNotebookReplica::UpsertObjectProperty(
    const std::string& pageId,
    const std::string& objectId,
    const std::string& propKey,
    const std::string& valueUtf8)
{
    return MintLocalOp(CrdtOpKind::UpsertObjectProp, objectId, pageId, propKey, valueUtf8);
}

CrdtOp CrdtNotebookReplica::DeleteObject(const std::string& objectId) {
    return MintLocalOp(CrdtOpKind::DeleteObject, objectId, "", "", "");
}

CrdtOp CrdtNotebookReplica::AddCommentReply(
    const std::string& threadId,
    const std::string& replyId,
    const std::string& bodyUtf8)
{
    return MintLocalOp(CrdtOpKind::AddComment, threadId, replyId, "", bodyUtf8);
}

bool CrdtNotebookReplica::ApplyOpInternal(const CrdtOp& op) {
    if (op.opId.empty()) return false;
    if (opsById_.find(op.opId) != opsById_.end()) {
        return false; // Idempotent: already applied
    }

    opsById_.emplace(op.opId, op);
    orderedOpLog_.push_back(op);
    localLamport_ = (std::max)(localLamport_, op.ts.lamport);
    auto& vcEntry = vectorClock_[op.ts.replicaId];
    vcEntry = (std::max)(vcEntry, op.seq);

    switch (op.kind) {
    case CrdtOpKind::InsertPage: {
        auto it = rgaPages_.find(op.targetId);
        if (it == rgaPages_.end()) {
            RgaNode node{};
            node.pageId = op.targetId;
            node.parentId = op.parentId.empty() ? "ROOT" : op.parentId;
            node.ts = op.ts;
            node.deleted = false;
            rgaPages_.emplace(op.targetId, std::move(node));
        } else {
            // Keep earliest deterministic anchor if page already inserted or tombstone arrived first
            if (it->second.parentId.empty()) {
                it->second.parentId = op.parentId.empty() ? "ROOT" : op.parentId;
                it->second.ts = op.ts;
            }
        }
        break;
    }
    case CrdtOpKind::DeletePage: {
        auto it = rgaPages_.find(op.targetId);
        if (it == rgaPages_.end()) {
            RgaNode tomb{};
            tomb.pageId = op.targetId;
            tomb.deleted = true;
            rgaPages_.emplace(op.targetId, std::move(tomb));
        } else {
            it->second.deleted = true;
        }
        break;
    }
    case CrdtOpKind::AddImmutableStroke: {
        auto it = strokes_.find(op.targetId);
        if (it == strokes_.end()) {
            StrokeEntry st{};
            st.pageId = op.parentId;
            st.payloadUtf8 = op.payloadUtf8;
            st.createdTs = op.ts;
            const auto delIt = objectDeletes_.find(op.targetId);
            if (delIt != objectDeletes_.end() && delIt->second > op.ts) {
                st.deleted = true;
                st.deletedTs = delIt->second;
            }
            strokes_.emplace(op.targetId, std::move(st));
        }
        break;
    }
    case CrdtOpKind::DeleteObject: {
        auto delIt = objectDeletes_.find(op.targetId);
        if (delIt == objectDeletes_.end() || op.ts > delIt->second) {
            objectDeletes_[op.targetId] = op.ts;
        }
        auto stIt = strokes_.find(op.targetId);
        if (stIt != strokes_.end() && op.ts > stIt->second.createdTs) {
            stIt->second.deleted = true;
            stIt->second.deletedTs = op.ts;
        }
        break;
    }
    case CrdtOpKind::UpsertObjectProp: {
        auto& props = objectProps_[op.targetId];
        auto it = props.find(op.propKey);
        if (it == props.end()) {
            props.emplace(op.propKey, LwwEntry{ op.ts, op.payloadUtf8 });
        } else {
            // Detect concurrent conflict (same or close lamport from distinct replicas with different values)
            if (it->second.ts.replicaId != op.ts.replicaId &&
                it->second.valueUtf8 != op.payloadUtf8 &&
                it->second.ts.lamport == op.ts.lamport) {
                ConflictSideBySideRecord rec{};
                rec.targetId = op.targetId;
                rec.propKey = op.propKey;
                rec.lamport = op.ts.lamport;
                if (op.ts > it->second.ts) {
                    rec.winningValueUtf8 = op.payloadUtf8;
                    rec.winningReplicaId = op.ts.replicaId;
                    rec.losingValueUtf8 = it->second.valueUtf8;
                    rec.losingReplicaId = it->second.ts.replicaId;
                } else {
                    rec.winningValueUtf8 = it->second.valueUtf8;
                    rec.winningReplicaId = it->second.ts.replicaId;
                    rec.losingValueUtf8 = op.payloadUtf8;
                    rec.losingReplicaId = op.ts.replicaId;
                }
                conflicts_.push_back(std::move(rec));
            }
            if (op.ts > it->second.ts) {
                it->second.ts = op.ts;
                it->second.valueUtf8 = op.payloadUtf8;
            }
        }
        break;
    }
    case CrdtOpKind::AddComment: {
        auto& list = commentThreads_[op.targetId];
        list.emplace_back(op.ts, op.payloadUtf8);
        std::sort(list.begin(), list.end(), [](const auto& a, const auto& b) {
            return a.first < b.first;
        });
        break;
    }
    case CrdtOpKind::ResolveComment: {
        auto& props = objectProps_["comment:" + op.targetId];
        auto it = props.find("resolved");
        if (it == props.end() || op.ts > it->second.ts) {
            props["resolved"] = LwwEntry{ op.ts, op.payloadUtf8 };
        }
        break;
    }
    }
    return true;
}

std::vector<CrdtOp> CrdtNotebookReplica::ExportDeltaSince(
    const std::map<std::string, std::uint64_t>& remoteClock) const
{
    std::vector<CrdtOp> delta;
    for (const auto& op : orderedOpLog_) {
        const auto it = remoteClock.find(op.ts.replicaId);
        const std::uint64_t seen = (it == remoteClock.end()) ? 0 : it->second;
        if (op.seq > seen) {
            delta.push_back(op);
        }
    }
    return delta;
}

std::size_t CrdtNotebookReplica::MergeRemoteOps(const std::vector<CrdtOp>& remoteOps) {
    std::size_t applied = 0;
    for (const auto& op : remoteOps) {
        if (ApplyOpInternal(op)) ++applied;
    }
    return applied;
}

json CrdtNotebookReplica::SerializeOpsJson(const std::vector<CrdtOp>& ops) {
    json arr = json::array();
    for (const auto& op : ops) {
        arr.push_back({
            { "op_id", op.opId },
            { "seq", op.seq },
            { "lamport", op.ts.lamport },
            { "replica", op.ts.replicaId },
            { "kind", static_cast<int>(op.kind) },
            { "target", op.targetId },
            { "parent", op.parentId },
            { "key", op.propKey },
            { "payload", op.payloadUtf8 }
        });
    }
    return arr;
}

std::vector<CrdtOp> CrdtNotebookReplica::DeserializeOpsJson(const json& arr) {
    std::vector<CrdtOp> out;
    if (!arr.is_array()) return out;
    out.reserve(arr.size());
    for (const auto& item : arr) {
        if (!item.is_object()) continue;
        CrdtOp op{};
        op.opId = item.value("op_id", "");
        op.seq = item.value("seq", std::uint64_t{ 0 });
        op.ts.lamport = item.value("lamport", std::uint64_t{ 0 });
        op.ts.replicaId = item.value("replica", "");
        op.kind = static_cast<CrdtOpKind>(item.value("kind", 4));
        op.targetId = item.value("target", "");
        op.parentId = item.value("parent", "");
        op.propKey = item.value("key", "");
        op.payloadUtf8 = item.value("payload", "");
        if (!op.opId.empty()) out.push_back(std::move(op));
    }
    return out;
}

bool CrdtNotebookReplica::ExportDeltaEnvelopeBytes(
    const std::map<std::string, std::uint64_t>& remoteClock,
    std::vector<std::uint8_t>& outBytes,
    std::string* outErr) const
{
    const auto delta = ExportDeltaSince(remoteClock);
    json env = {
        { "notebook_id", notebookId_ },
        { "replica_id", replicaId_ },
        { "e2ee", e2eeEnabled_ },
        { "ops", SerializeOpsJson(delta) }
    };
    const std::string dump = env.dump();
    std::vector<std::uint8_t> plain(dump.begin(), dump.end());
    if (!e2eeEnabled_) {
        outBytes = std::move(plain);
        return true;
    }
    return CudocCrypto::EncryptBytes(plain, e2eePassphraseUtf8_, outBytes, outErr);
}

bool CrdtNotebookReplica::ImportDeltaEnvelopeBytes(
    const std::vector<std::uint8_t>& envelopeBytes,
    std::size_t* outAppliedCount,
    std::string* outErr)
{
    std::vector<std::uint8_t> plain;
    if (CudocCrypto::IsEncryptedCudocBlob(envelopeBytes.data(), envelopeBytes.size())) {
        if (!e2eeEnabled_ || e2eePassphraseUtf8_.empty()) {
            if (outErr) *outErr = "Encrypted CRDT delta requires E2EE passphrase.";
            return false;
        }
        if (!CudocCrypto::DecryptBytes(envelopeBytes.data(), envelopeBytes.size(), e2eePassphraseUtf8_, plain, outErr)) {
            return false;
        }
    } else {
        if (e2eeEnabled_) {
            if (outErr) *outErr = "E2EE notebook rejects unencrypted plaintext CRDT delta envelope.";
            return false;
        }
        plain = envelopeBytes;
    }

    try {
        const json env = json::parse(plain.begin(), plain.end());
        if (!env.is_object()) {
            if (outErr) *outErr = "Invalid CRDT delta envelope root.";
            return false;
        }
        const std::string envNotebookId = env.value("notebook_id", "");
        if (envNotebookId.empty() || envNotebookId != notebookId_) {
            if (outErr) {
                *outErr = "CRDT delta notebook_id mismatch: expected '" + notebookId_ +
                          "', got '" + envNotebookId + "'.";
            }
            return false;
        }
        const auto ops = DeserializeOpsJson(env.value("ops", json::array()));
        const std::size_t applied = MergeRemoteOps(ops);
        if (outAppliedCount) *outAppliedCount = applied;
        return true;
    } catch (const std::exception& ex) {
        if (outErr) *outErr = ex.what();
        return false;
    }
}

bool CrdtNotebookReplica::WriteDeltaToSyncFolder(const fs::path& syncDir, std::string* outErr) const {
    std::error_code ec;
    fs::create_directories(syncDir, ec);
    std::vector<std::uint8_t> bytes;
    if (!ExportDeltaEnvelopeBytes({}, bytes, outErr)) return false;
    const fs::path outPath = syncDir / fs::u8path(notebookId_ + "_" + replicaId_ + ".crdt");
    const fs::path tmpPath = syncDir / fs::u8path(notebookId_ + "_" + replicaId_ + ".crdt.tmp");
    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            if (outErr) *outErr = "Failed to open temporary CRDT sync delta file for write.";
            return false;
        }
        ofs.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        ofs.flush();
        if (!ofs.good()) {
            ofs.close();
            fs::remove(tmpPath, ec);
            if (outErr) *outErr = "Failed to flush CRDT sync delta file.";
            return false;
        }
    }
    fs::rename(tmpPath, outPath, ec);
    if (ec) {
        fs::remove(outPath, ec);
        ec.clear();
        fs::rename(tmpPath, outPath, ec);
        if (ec) {
            std::error_code ec2;
            fs::remove(tmpPath, ec2);
            if (outErr) *outErr = "Failed to atomically replace CRDT sync delta file.";
            return false;
        }
    }
    return true;
}

std::size_t CrdtNotebookReplica::PullDeltasFromSyncFolder(const fs::path& syncDir, std::string* outErr) {
    std::size_t totalApplied = 0;
    std::error_code ec;
    if (!fs::exists(syncDir, ec)) return 0;
    const std::string requiredPrefix = notebookId_ + "_";
    const std::string ownFileName = notebookId_ + "_" + replicaId_ + ".crdt";
    std::string lastErr;
    for (const auto& entry : fs::directory_iterator(syncDir, ec)) {
        if (!entry.is_regular_file()) continue;
        if (entry.path().extension() != ".crdt") continue;
        const auto fnameU8 = entry.path().filename().u8string();
        const std::string fname(reinterpret_cast<const char*>(fnameU8.data()), fnameU8.size());
        if (fname == ownFileName) continue;
        if (fname.rfind(requiredPrefix, 0) != 0) continue;
        std::ifstream ifs(entry.path(), std::ios::binary);
        if (!ifs) continue;
        std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        std::size_t applied = 0;
        std::string itemErr;
        if (ImportDeltaEnvelopeBytes(bytes, &applied, &itemErr)) {
            totalApplied += applied;
        } else if (!itemErr.empty()) {
            lastErr = itemErr;
        }
    }
    if (totalApplied == 0 && !lastErr.empty() && outErr) {
        *outErr = lastErr;
    }
    return totalApplied;
}

std::vector<std::string> CrdtNotebookReplica::MaterializePageOrder() const {
    // RGA DFS traversal: children of each parent sorted DESCENDING by HlcTimestamp (standard RGA)
    std::unordered_map<std::string, std::vector<const RgaNode*>> children;
    for (const auto& kv : rgaPages_) {
        const std::string p = kv.second.parentId.empty() ? "ROOT" : kv.second.parentId;
        children[p].push_back(&kv.second);
    }
    for (auto& kv : children) {
        std::sort(kv.second.begin(), kv.second.end(), [](const RgaNode* a, const RgaNode* b) {
            if (a->ts == b->ts) return a->pageId < b->pageId;
            return b->ts < a->ts; // Higher timestamp first directly after parent
        });
    }

    std::vector<std::string> result;
    std::unordered_set<std::string> visited;
    std::function<void(const std::string&)> dfs = [&](const std::string& pid) {
        const auto it = children.find(pid);
        if (it == children.end()) return;
        for (const RgaNode* node : it->second) {
            if (!visited.insert(node->pageId).second) continue;
            if (!node->deleted) {
                result.push_back(node->pageId);
            }
            dfs(node->pageId);
        }
    };
    dfs("ROOT");

    // Orphan fallback (in case parent insert hasn't arrived yet)
    std::vector<const RgaNode*> orphans;
    for (const auto& kv : rgaPages_) {
        if (!visited.count(kv.first) && !kv.second.deleted) {
            orphans.push_back(&kv.second);
        }
    }
    std::sort(orphans.begin(), orphans.end(), [](const RgaNode* a, const RgaNode* b) {
        if (a->ts == b->ts) return a->pageId < b->pageId;
        return a->ts < b->ts;
    });
    for (const RgaNode* o : orphans) result.push_back(o->pageId);
    return result;
}

std::vector<std::string> CrdtNotebookReplica::ActiveStrokesOnPage(const std::string& pageId) const {
    std::vector<std::pair<HlcTimestamp, std::string>> active;
    for (const auto& kv : strokes_) {
        if (kv.second.pageId == pageId && !kv.second.deleted) {
            active.emplace_back(kv.second.createdTs, kv.first);
        }
    }
    std::sort(active.begin(), active.end(), [](const auto& a, const auto& b) {
        if (a.first == b.first) return a.second < b.second;
        return a.first < b.first;
    });
    std::vector<std::string> out;
    out.reserve(active.size());
    for (auto& p : active) out.push_back(std::move(p.second));
    return out;
}

std::string CrdtNotebookReplica::GetObjectProperty(const std::string& objectId, const std::string& propKey) const {
    if (!IsObjectAlive(objectId)) return {};
    const auto it = objectProps_.find(objectId);
    if (it == objectProps_.end()) return {};
    const auto pit = it->second.find(propKey);
    return (pit == it->second.end()) ? std::string{} : pit->second.valueUtf8;
}

bool CrdtNotebookReplica::IsObjectAlive(const std::string& objectId) const {
    const auto delIt = objectDeletes_.find(objectId);
    if (delIt == objectDeletes_.end()) return true;
    // Check if any property write is strictly newer than delete tombstone
    const auto pit = objectProps_.find(objectId);
    if (pit != objectProps_.end()) {
        for (const auto& kv : pit->second) {
            if (kv.second.ts > delIt->second) return true;
        }
    }
    return false;
}

std::string CrdtNotebookReplica::ComputeCanonicalStateHash() const {
    std::ostringstream oss;
    oss << "PAGES:";
    for (const auto& p : MaterializePageOrder()) oss << p << ",";
    oss << "|STROKES:";
    std::map<std::string, std::string> sortedStrokes;
    for (const auto& kv : strokes_) {
        if (!kv.second.deleted) {
            sortedStrokes[kv.first] = kv.second.pageId + "=" + kv.second.payloadUtf8;
        }
    }
    for (const auto& kv : sortedStrokes) oss << kv.first << ":" << kv.second << ";";
    oss << "|OBJS:";
    std::map<std::string, std::map<std::string, std::string>> sortedObjs;
    for (const auto& kv : objectProps_) {
        if (!IsObjectAlive(kv.first)) continue;
        for (const auto& pkv : kv.second) {
            sortedObjs[kv.first][pkv.first] = pkv.second.valueUtf8;
        }
    }
    for (const auto& kv : sortedObjs) {
        oss << kv.first << "{";
        for (const auto& pkv : kv.second) oss << pkv.first << "=" << pkv.second << ",";
        oss << "};";
    }
    oss << "|COMMENTS:";
    std::map<std::string, std::vector<std::pair<HlcTimestamp, std::string>>> sortedComments(
        commentThreads_.begin(), commentThreads_.end());
    for (auto& kv : sortedComments) {
        std::sort(kv.second.begin(), kv.second.end(), [](const auto& a, const auto& b) {
            if (a.first == b.first) return a.second < b.second;
            return a.first < b.first;
        });
        oss << kv.first << "[";
        for (const auto& entry : kv.second) {
            oss << entry.first.lamport << "@" << entry.first.replicaId << ":" << entry.second << "|";
        }
        oss << "];";
    }
    return Fnv1a64Hex(oss.str());
}

void CrdtNotebookReplica::UpdatePresence(CollaboratorPresence p) {
    if (p.replicaId.empty()) return;
    presences_[p.replicaId] = std::move(p);
}

std::vector<CollaboratorPresence> CrdtNotebookReplica::ActivePresences() const {
    std::vector<CollaboratorPresence> out;
    out.reserve(presences_.size());
    for (const auto& kv : presences_) out.push_back(kv.second);
    return out;
}

CloudShareLink CrdtNotebookReplica::CreateShareLink(ShareLinkScope scope, std::uint64_t expiresAtEpochSec) {
    CloudShareLink link{};
    std::uint8_t rnd[32]{};
    if (!CudocCrypto::FillRandomBytes(rnd, sizeof(rnd))) {
        // Fail closed: never mint a predictable sequential share token if OS CSPRNG fails
        link.revoked = true;
        return link;
    }
    static constexpr char kHex[] = "0123456789abcdef";
    std::string hex;
    hex.reserve(sizeof(rnd) * 2u);
    for (std::uint8_t b : rnd) {
        hex.push_back(kHex[(b >> 4) & 0x0Fu]);
        hex.push_back(kHex[b & 0x0Fu]);
    }
    ++nextLinkSeq_;
    link.tokenId = "cushare_" + hex;
    link.notebookId = notebookId_;
    link.scope = scope;
    link.expiresAtEpochSec = expiresAtEpochSec;
    link.revoked = false;
    link.webViewerAllowed = !e2eeEnabled_;
    shareLinks_.push_back(link);
    return link;
}

bool CrdtNotebookReplica::RevokeShareLink(const std::string& tokenId) {
    for (auto& link : shareLinks_) {
        if (link.tokenId == tokenId) {
            link.revoked = true;
            return true;
        }
    }
    return false;
}

bool CrdtNotebookReplica::CanOpenLinkInPublicWebViewer(
    const std::string& tokenId,
    std::uint64_t nowEpochSec) const
{
    if (e2eeEnabled_) return false; // Hard security rule: E2EE disables public web viewer
    for (const auto& link : shareLinks_) {
        if (link.tokenId == tokenId) {
            if (link.revoked || !link.webViewerAllowed) return false;
            if (link.expiresAtEpochSec > 0 && nowEpochSec > link.expiresAtEpochSec) return false;
            return true;
        }
    }
    return false;
}

} // namespace DocStudio::CrdtSync
