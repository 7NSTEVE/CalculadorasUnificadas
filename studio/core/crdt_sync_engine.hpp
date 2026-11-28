#pragma once

#include "cudoc_crypto.hpp"
#include "doc_types.hpp"
#include "document_model.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace DocStudio::CrdtSync {

// ============================================================================
// Offline-First CRDT Collaboration & Cloud Sync Engine (Phase 3.10)
//   - Page order: RGA (Replicated Growable Array) with deterministic tie-break
//   - Object properties: LWW-Element-Map keyed by Lamport timestamp + replicaId
//   - Ink strokes: immutable append-only blocks with soft-delete tombstones
//   - Optional per-notebook E2EE (AES-256-GCM via CudocCrypto) disabling web preview
//   - Share links (View / Comment / Edit) with expiration & revocation
//   - Collaborator presence cursors & threaded comments
// ============================================================================

struct HlcTimestamp {
    std::uint64_t lamport = 0;
    std::string replicaId;

    bool operator==(const HlcTimestamp& o) const noexcept {
        return lamport == o.lamport && replicaId == o.replicaId;
    }
    bool operator<(const HlcTimestamp& o) const noexcept {
        if (lamport != o.lamport) return lamport < o.lamport;
        return replicaId < o.replicaId;
    }
    bool operator>(const HlcTimestamp& o) const noexcept { return o < *this; }
};

enum class CrdtOpKind : std::uint8_t {
    InsertPage = 0,       // RGA insert after `parentId`
    DeletePage = 1,       // RGA tombstone for page `targetId`
    AddImmutableStroke = 2, // Append-only stroke block on `parentId` (pageId)
    DeleteObject = 3,     // LWW tombstone for `targetId`
    UpsertObjectProp = 4, // LWW property write on `targetId` (`propKey` -> `payloadJson`)
    AddComment = 5,       // Append-only comment reply on `targetId` (threadId)
    ResolveComment = 6    // LWW bool resolved flag on `targetId` (threadId)
};

struct CrdtOp {
    std::string opId;      // unique: "<replicaId>:<seq>"
    std::uint64_t seq = 0; // per-replica monotonic sequence
    HlcTimestamp ts{};
    CrdtOpKind kind = CrdtOpKind::UpsertObjectProp;
    std::string targetId;
    std::string parentId;  // pageId for strokes/objects, or RGA predecessor pageId ("ROOT")
    std::string propKey;
    std::string payloadUtf8;
};

struct ConflictSideBySideRecord {
    std::string targetId;
    std::string propKey;
    std::string winningValueUtf8;
    std::string winningReplicaId;
    std::string losingValueUtf8;
    std::string losingReplicaId;
    std::uint64_t lamport = 0;
};

struct CollaboratorPresence {
    std::string replicaId;
    std::string displayNameUtf8;
    std::string colorHexUtf8 = "#1A73E8FF";
    std::string pageId;
    double x = 0.0;
    double y = 0.0;
    std::uint64_t updatedAtMs = 0;
};

enum class ShareLinkScope : std::uint8_t {
    View = 0,
    Comment = 1,
    Edit = 2
};

struct CloudShareLink {
    std::string tokenId;
    std::string notebookId;
    ShareLinkScope scope = ShareLinkScope::View;
    std::uint64_t expiresAtEpochSec = 0; // 0 = no expiry
    bool revoked = false;
    bool webViewerAllowed = true; // forced false when notebook is E2EE!
};

class CrdtNotebookReplica {
public:
    explicit CrdtNotebookReplica(std::string replicaId, std::string notebookId = "nb_default");

    const std::string& ReplicaId() const noexcept { return replicaId_; }
    const std::string& NotebookId() const noexcept { return notebookId_; }

    // E2EE per-notebook toggle: when enabled, public web viewer is blocked (security gate)
    void EnableE2EE(std::string passphraseUtf8);
    void DisableE2EE();
    bool IsE2EEEnabled() const noexcept { return e2eeEnabled_; }

    // Local CRDT mutations (immediately persisted in local oplog, works 100% offline)
    CrdtOp InsertPageAfter(const std::string& pageId, const std::string& afterPageId = "ROOT");
    CrdtOp DeletePage(const std::string& pageId);
    CrdtOp AddImmutableStroke(const std::string& pageId, const std::string& strokeId, const std::string& strokePayloadJson);
    CrdtOp UpsertObjectProperty(const std::string& pageId, const std::string& objectId, const std::string& propKey, const std::string& valueUtf8);
    CrdtOp DeleteObject(const std::string& objectId);
    CrdtOp AddCommentReply(const std::string& threadId, const std::string& replyId, const std::string& bodyUtf8);

    // Vector-clock delta exchange (commutative, associative, idempotent!)
    std::map<std::string, std::uint64_t> VectorClock() const noexcept { return vectorClock_; }
    std::vector<CrdtOp> ExportDeltaSince(const std::map<std::string, std::uint64_t>& remoteClock) const;
    std::size_t MergeRemoteOps(const std::vector<CrdtOp>& remoteOps);

    // Encrypted wire envelope for cloud / folder sync when E2EE is enabled
    bool ExportDeltaEnvelopeBytes(
        const std::map<std::string, std::uint64_t>& remoteClock,
        std::vector<std::uint8_t>& outBytes,
        std::string* outErr = nullptr) const;
    bool ImportDeltaEnvelopeBytes(
        const std::vector<std::uint8_t>& envelopeBytes,
        std::size_t* outAppliedCount = nullptr,
        std::string* outErr = nullptr);

    // Folder-sync CRDT delta persistence (iCloud Drive / OneDrive / Google Drive / Syncthing)
    bool WriteDeltaToSyncFolder(const std::filesystem::path& syncDir, std::string* outErr = nullptr) const;
    std::size_t PullDeltasFromSyncFolder(const std::filesystem::path& syncDir, std::string* outErr = nullptr);

    // Materialized deterministic state
    std::vector<std::string> MaterializePageOrder() const;
    std::vector<std::string> ActiveStrokesOnPage(const std::string& pageId) const;
    std::string GetObjectProperty(const std::string& objectId, const std::string& propKey) const;
    bool IsObjectAlive(const std::string& objectId) const;
    std::size_t TotalOpCount() const noexcept { return opsById_.size(); }
    const std::vector<ConflictSideBySideRecord>& RecordedConflicts() const noexcept { return conflicts_; }
    std::string ComputeCanonicalStateHash() const;

    // Presence & Share Links
    void UpdatePresence(CollaboratorPresence p);
    std::vector<CollaboratorPresence> ActivePresences() const;

    CloudShareLink CreateShareLink(ShareLinkScope scope, std::uint64_t expiresAtEpochSec = 0);
    bool RevokeShareLink(const std::string& tokenId);
    bool CanOpenLinkInPublicWebViewer(const std::string& tokenId, std::uint64_t nowEpochSec) const;
    const std::vector<CloudShareLink>& ShareLinks() const noexcept { return shareLinks_; }

    // Serialization helpers
    static nlohmann::json SerializeOpsJson(const std::vector<CrdtOp>& ops);
    static std::vector<CrdtOp> DeserializeOpsJson(const nlohmann::json& arr);

private:
    struct RgaNode {
        std::string pageId;
        std::string parentId;
        HlcTimestamp ts{};
        bool deleted = false;
    };
    struct LwwEntry {
        HlcTimestamp ts{};
        std::string valueUtf8;
    };
    struct StrokeEntry {
        std::string pageId;
        std::string payloadUtf8;
        HlcTimestamp createdTs{};
        bool deleted = false;
        HlcTimestamp deletedTs{};
    };

    std::string replicaId_;
    std::string notebookId_;
    std::uint64_t localLamport_ = 0;
    std::uint64_t localSeq_ = 0;
    bool e2eeEnabled_ = false;
    std::string e2eePassphraseUtf8_;

    std::map<std::string, std::uint64_t> vectorClock_;
    std::unordered_map<std::string, CrdtOp> opsById_;
    std::vector<CrdtOp> orderedOpLog_;

    std::unordered_map<std::string, RgaNode> rgaPages_;
    std::unordered_map<std::string, StrokeEntry> strokes_;
    std::unordered_map<std::string, std::map<std::string, LwwEntry>> objectProps_;
    std::unordered_map<std::string, HlcTimestamp> objectDeletes_;
    std::unordered_map<std::string, std::vector<std::pair<HlcTimestamp, std::string>>> commentThreads_;
    std::vector<ConflictSideBySideRecord> conflicts_;

    std::unordered_map<std::string, CollaboratorPresence> presences_;
    std::vector<CloudShareLink> shareLinks_;
    std::uint64_t nextLinkSeq_ = 1;

    CrdtOp MintLocalOp(CrdtOpKind kind, std::string targetId, std::string parentId, std::string propKey, std::string payload);
    bool ApplyOpInternal(const CrdtOp& op);
};

} // namespace DocStudio::CrdtSync
