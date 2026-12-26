#pragma once

#include "burnmail/burnmail.h"
#include "AttachmentHelper.h"

#include <cstdint>
#include <string>
#include <vector>

namespace BurnMail::UiCommon {

struct LocalDraft {
    std::string                 draft_id;
    std::string                 account_id;
    std::string                 to;
    std::string                 cc;
    std::string                 bcc;
    std::string                 subject;
    std::string                 body;
    std::string                 format = "markdown";
    std::string                 in_reply_to;
    std::string                 references;
    int64_t                     updated_ms       = 0;
    size_t                      attachment_count = 0;
    std::vector<DraftAttachment> attachments;
};

inline std::string SaveLocalDraft(
    bm_client_t*     client,
    const LocalDraft& draft,
    std::string*     out_error = nullptr)
{
    if (!client) {
        if (out_error) *out_error = "Client not initialized";
        return {};
    }

    std::vector<bm_local_draft_attachment_t> c_atts;
    c_atts.reserve(draft.attachments.size());
    for (const auto& a : draft.attachments) {
        bm_local_draft_attachment_t ca{};
        ca.filename  = const_cast<char*>(a.filename.c_str());
        ca.mime_type = const_cast<char*>(a.mime_type.c_str());
        ca.data      = a.bytes.empty() ? nullptr : const_cast<uint8_t*>(a.bytes.data());
        ca.data_len  = a.bytes.size();
        c_atts.push_back(ca);
    }

    bm_local_draft_t cd{};
    cd.draft_id         = draft.draft_id.empty() ? nullptr : const_cast<char*>(draft.draft_id.c_str());
    cd.account_id       = draft.account_id.empty() ? nullptr : const_cast<char*>(draft.account_id.c_str());
    cd.to               = const_cast<char*>(draft.to.c_str());
    cd.cc               = const_cast<char*>(draft.cc.c_str());
    cd.bcc              = const_cast<char*>(draft.bcc.c_str());
    cd.subject          = const_cast<char*>(draft.subject.c_str());
    cd.body             = const_cast<char*>(draft.body.c_str());
    cd.format           = const_cast<char*>(draft.format.empty() ? "markdown" : draft.format.c_str());
    cd.in_reply_to      = const_cast<char*>(draft.in_reply_to.c_str());
    cd.references       = const_cast<char*>(draft.references.c_str());
    cd.updated_ms       = draft.updated_ms;
    cd.attachments      = c_atts.empty() ? nullptr : c_atts.data();
    cd.attachment_count = c_atts.size();

    char* saved_id = nullptr;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_local_draft_save(client, &cd, &saved_id, &err);
    if (st != BM_OK) {
        if (out_error) *out_error = (err && err->message) ? err->message : "Failed to save draft";
        bm_error_free(err);
        return {};
    }
    std::string id = saved_id ? saved_id : "";
    bm_string_free(saved_id);
    return id;
}

inline std::vector<LocalDraft> ListLocalDrafts(
    bm_client_t*       client,
    const std::string& account_id_filter = {})
{
    std::vector<LocalDraft> out;
    if (!client) return out;
    bm_local_draft_list_t* list = nullptr;
    bm_error_t* err = nullptr;
    const char* acc = account_id_filter.empty() ? nullptr : account_id_filter.c_str();
    if (bm_local_draft_list(client, acc, &list, &err) == BM_OK && list) {
        out.reserve(list->count);
        for (size_t i = 0; i < list->count; ++i) {
            const auto& c = list->items[i];
            LocalDraft d;
            if (c.draft_id)    d.draft_id    = c.draft_id;
            if (c.account_id)  d.account_id  = c.account_id;
            if (c.to)          d.to          = c.to;
            if (c.cc)          d.cc          = c.cc;
            if (c.bcc)         d.bcc         = c.bcc;
            if (c.subject)     d.subject     = c.subject;
            if (c.body)        d.body        = c.body;
            if (c.format)      d.format      = c.format;
            if (c.in_reply_to) d.in_reply_to = c.in_reply_to;
            if (c.references)  d.references  = c.references;
            d.updated_ms       = c.updated_ms;
            d.attachment_count = c.attachment_count;
            out.push_back(std::move(d));
        }
        bm_local_draft_list_free(list);
    }
    bm_error_free(err);
    return out;
}

inline bool LoadLocalDraft(
    bm_client_t*       client,
    const std::string& draft_id,
    LocalDraft&        out_draft)
{
    if (!client || draft_id.empty()) return false;
    bm_local_draft_t* c = nullptr;
    bm_error_t* err = nullptr;
    if (bm_local_draft_get(client, draft_id.c_str(), &c, &err) != BM_OK || !c) {
        bm_error_free(err);
        return false;
    }
    LocalDraft d;
    if (c->draft_id)    d.draft_id    = c->draft_id;
    if (c->account_id)  d.account_id  = c->account_id;
    if (c->to)          d.to          = c->to;
    if (c->cc)          d.cc          = c->cc;
    if (c->bcc)         d.bcc         = c->bcc;
    if (c->subject)     d.subject     = c->subject;
    if (c->body)        d.body        = c->body;
    if (c->format)      d.format      = c->format;
    if (c->in_reply_to) d.in_reply_to = c->in_reply_to;
    if (c->references)  d.references  = c->references;
    d.updated_ms       = c->updated_ms;
    d.attachment_count = c->attachment_count;
    if (c->attachments && c->attachment_count > 0) {
        d.attachments.reserve(c->attachment_count);
        for (size_t i = 0; i < c->attachment_count; ++i) {
            DraftAttachment att;
            att.filename  = c->attachments[i].filename ? c->attachments[i].filename : "attachment.bin";
            att.mime_type = c->attachments[i].mime_type ? c->attachments[i].mime_type : "application/octet-stream";
            if (c->attachments[i].data && c->attachments[i].data_len > 0) {
                att.bytes.assign(c->attachments[i].data, c->attachments[i].data + c->attachments[i].data_len);
            }
            d.attachments.push_back(std::move(att));
        }
    }
    bm_local_draft_free(c);
    out_draft = std::move(d);
    return true;
}

inline bool DeleteLocalDraft(bm_client_t* client, const std::string& draft_id) {
    if (!client || draft_id.empty()) return false;
    bm_error_t* err = nullptr;
    bm_status_t st = bm_local_draft_delete(client, draft_id.c_str(), &err);
    bm_error_free(err);
    return st == BM_OK;
}

} // namespace BurnMail::UiCommon
