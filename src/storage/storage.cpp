#include "storage/storage.hpp"

#include <nlohmann/json.hpp>
#include <sqlite3.h>

#include <utility>

namespace bm
{
	namespace
	{
		using json = nlohmann::json;

		class Stmt
		{
		public:
			Stmt() = default;

			~Stmt()
			{
				if (stmt_) sqlite3_finalize(stmt_);
			}

			Stmt(const Stmt &) = delete;

			Stmt &operator=(const Stmt &) = delete;

			sqlite3_stmt **put()
			{
				return &stmt_;
			}

			sqlite3_stmt *get() const
			{
				return stmt_;
			}

		private:
			sqlite3_stmt *stmt_ = nullptr;
		};

		std::string col_text(sqlite3_stmt *stmt, int col)
		{
			const unsigned char *txt = sqlite3_column_text(stmt, col);
			if (!txt) return {};
			int bytes = sqlite3_column_bytes(stmt, col);
			return std::string(
				reinterpret_cast<const char *>(txt),
				static_cast<size_t>(bytes));
		}

		std::string serialize_addresses(const std::vector<AddressRecord> &addrs)
		{
			json arr = json::array();
			for (const auto &a: addrs)
			{
				arr.push_back({{"name", a.display_name}, {"email", a.email}});
			}
			return arr.dump();
		}

		std::vector<AddressRecord> deserialize_addresses(const std::string &raw)
		{
			std::vector<AddressRecord> out;
			if (raw.empty()) return out;
			auto parsed = json::parse(raw, nullptr, false);
			if (!parsed.is_array()) return out;
			for (const auto &item: parsed)
			{
				if (!item.is_object()) continue;
				AddressRecord rec;
				rec.display_name = item.value("name", "");
				rec.email        = item.value("email", "");
				out.push_back(std::move(rec));
			}
			return out;
		}

		std::string serialize_attachments(const std::vector<AttachmentMetaRecord> &atts)
		{
			json arr = json::array();
			for (const auto &a: atts)
			{
				arr.push_back(
					{
						{"part_id", a.part_id},
						{"filename", a.filename},
						{"mime_type", a.mime_type},
						{"content_id", a.content_id},
						{"size_bytes", a.size_bytes},
						{"is_inline", a.is_inline}
					});
			}
			return arr.dump();
		}

		std::vector<AttachmentMetaRecord> deserialize_attachments(const std::string &raw)
		{
			std::vector<AttachmentMetaRecord> out;
			if (raw.empty()) return out;
			auto parsed = json::parse(raw, nullptr, false);
			if (!parsed.is_array()) return out;
			for (const auto &item: parsed)
			{
				if (!item.is_object()) continue;
				AttachmentMetaRecord rec;
				rec.part_id    = item.value("part_id", "");
				rec.filename   = item.value("filename", "");
				rec.mime_type  = item.value("mime_type", "");
				rec.content_id = item.value("content_id", "");
				rec.size_bytes = item.value("size_bytes", uint64_t{0});
				rec.is_inline  = item.value("is_inline", false);
				out.push_back(std::move(rec));
			}
			return out;
		}

		void bind_text(sqlite3_stmt *stmt, int idx, std::string_view sv)
		{
			sqlite3_bind_text(
				stmt,
				idx,
				sv.data(),
				static_cast<int>(sv.size()),
				SQLITE_TRANSIENT);
		}

		constexpr const char *kSchemaSql = R"SQL(
PRAGMA foreign_keys = ON;
PRAGMA busy_timeout = 5000;

CREATE TABLE IF NOT EXISTS accounts (
    account_id   TEXT PRIMARY KEY,
    email        TEXT NOT NULL,
    display_name TEXT NOT NULL DEFAULT '',
    provider     INTEGER NOT NULL DEFAULT 0,
    auth_kind    INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS folders (
    account_id      TEXT NOT NULL,
    folder_id       TEXT NOT NULL,
    display_name    TEXT NOT NULL,
    delimiter       TEXT NOT NULL DEFAULT '/',
    role            INTEGER NOT NULL DEFAULT 0,
    total_count     INTEGER NOT NULL DEFAULT 0,
    unread_count    INTEGER NOT NULL DEFAULT 0,
    uid_validity    INTEGER NOT NULL DEFAULT 0,
    last_synced_uid INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (account_id, folder_id),
    FOREIGN KEY (account_id) REFERENCES accounts(account_id) ON DELETE CASCADE
);

CREATE TABLE IF NOT EXISTS messages (
    account_id       TEXT NOT NULL,
    folder_id        TEXT NOT NULL,
    message_uid      TEXT NOT NULL,
    message_id       TEXT NOT NULL DEFAULT '',
    thread_id        TEXT NOT NULL DEFAULT '',
    subject          TEXT NOT NULL DEFAULT '',
    snippet          TEXT NOT NULL DEFAULT '',
    from_name        TEXT NOT NULL DEFAULT '',
    from_email       TEXT NOT NULL DEFAULT '',
    to_json          TEXT NOT NULL DEFAULT '[]',
    cc_json          TEXT NOT NULL DEFAULT '[]',
    reply_to_json    TEXT NOT NULL DEFAULT '[]',
    date_ms          INTEGER NOT NULL DEFAULT 0,
    flags            INTEGER NOT NULL DEFAULT 0,
    size_bytes       INTEGER NOT NULL DEFAULT 0,
    has_attachments  INTEGER NOT NULL DEFAULT 0,
    body_plain       TEXT NOT NULL DEFAULT '',
    body_html        TEXT NOT NULL DEFAULT '',
    attachments_json TEXT NOT NULL DEFAULT '[]',
    body_fetched     INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (account_id, folder_id, message_uid),
    FOREIGN KEY (account_id, folder_id) REFERENCES folders(account_id, folder_id) ON DELETE CASCADE
);

CREATE INDEX IF NOT EXISTS idx_messages_folder_date
    ON messages(account_id, folder_id, date_ms DESC);
)SQL";
	} // namespace

	Storage::~Storage()
	{
		close();
	}

	Error Storage::last_sqlite_error(std::string_view context) const
	{
		int         code = db_ ? sqlite3_errcode(db_) : SQLITE_ERROR;
		const char *msg  = db_ ? sqlite3_errmsg(db_) : "Database not open";
		return Error::make(BM_ERR_STORAGE, std::string(context) + ": " + msg, code);
	}

	Result<void> Storage::exec_sql(const char *sql)
	{
		char *errmsg = nullptr;
		int   rc     = sqlite3_exec(db_, sql, nullptr, nullptr, &errmsg);
		if (rc != SQLITE_OK)
		{
			std::string msg = errmsg ? errmsg : "SQLite exec failed";
			if (errmsg) sqlite3_free(errmsg);
			return Error::make(BM_ERR_STORAGE, std::move(msg), rc);
		}
		return {};
	}

	Result<void> Storage::open(std::string_view db_path)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (db_)
		{
			sqlite3_close(db_);
			db_ = nullptr;
		}

		std::string path_str(db_path.empty() ? ":memory:" : db_path);
		int         rc = sqlite3_open_v2(
				path_str.c_str(),
				&db_,
				SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX,
				nullptr
			);
		if (rc != SQLITE_OK)
		{
			Error err = last_sqlite_error("sqlite3_open_v2 failed");
			if (db_)
			{
				sqlite3_close(db_);
				db_ = nullptr;
			}
			return err;
		}

		if (path_str != ":memory:")
		{
			(void) exec_sql("PRAGMA journal_mode = WAL;");
		}
		return exec_sql(kSchemaSql);
	}

	void Storage::close()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (db_)
		{
			sqlite3_close(db_);
			db_ = nullptr;
		}
	}

	Result<void> Storage::upsert_account_meta(
			std::string_view   account_id,
			std::string_view   email,
			std::string_view   display_name,
			bm_provider_kind_t provider,
			bm_auth_kind_t     auth_kind
		)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!db_) return Error::make(BM_ERR_STORAGE, "Storage is not open");

		Stmt        stmt;
		const char *sql =
				"INSERT INTO accounts(account_id, email, display_name, provider, auth_kind) "
				"VALUES(?1, ?2, ?3, ?4, ?5) "
				"ON CONFLICT(account_id) DO UPDATE SET "
				"email = excluded.email, display_name = excluded.display_name, "
				"provider = excluded.provider, auth_kind = excluded.auth_kind;";
		if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
		{
			return last_sqlite_error("prepare upsert_account_meta");
		}
		bind_text(stmt.get(), 1, account_id);
		bind_text(stmt.get(), 2, email);
		bind_text(stmt.get(), 3, display_name);
		sqlite3_bind_int(stmt.get(), 4, static_cast<int>(provider));
		sqlite3_bind_int(stmt.get(), 5, static_cast<int>(auth_kind));

		if (sqlite3_step(stmt.get()) != SQLITE_DONE)
		{
			return last_sqlite_error("step upsert_account_meta");
		}
		return {};
	}

	Result<void> Storage::remove_account(std::string_view account_id)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!db_) return Error::make(BM_ERR_STORAGE, "Storage is not open");

		Stmt stmt;
		if (sqlite3_prepare_v2(
			db_,
			"DELETE FROM accounts WHERE account_id = ?1;",
			-1,
			stmt.put(),
			nullptr) != SQLITE_OK)
		{
			return last_sqlite_error("prepare remove_account");
		}
		bind_text(stmt.get(), 1, account_id);
		if (sqlite3_step(stmt.get()) != SQLITE_DONE)
		{
			return last_sqlite_error("step remove_account");
		}
		return {};
	}

	Result<void> Storage::upsert_folders(
		std::string_view                 account_id,
		const std::vector<FolderRecord> &folders)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!db_) return Error::make(BM_ERR_STORAGE, "Storage is not open");

		auto begin = exec_sql("BEGIN IMMEDIATE;");
		if (!begin) return begin.error();

		Stmt        stmt;
		const char *sql =
				"INSERT INTO folders(account_id, folder_id, display_name, delimiter, role, total_count, unread_count, uid_validity) "
				"VALUES(?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8) "
				"ON CONFLICT(account_id, folder_id) DO UPDATE SET "
				"display_name = excluded.display_name, delimiter = excluded.delimiter, "
				"role = excluded.role, total_count = excluded.total_count, "
				"unread_count = excluded.unread_count, "
				"uid_validity = CASE WHEN excluded.uid_validity > 0 THEN excluded.uid_validity ELSE folders.uid_validity END;";

		if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
		{
			(void) exec_sql("ROLLBACK;");
			return last_sqlite_error("prepare upsert_folders");
		}

		for (const auto &f: folders)
		{
			sqlite3_reset(stmt.get());
			sqlite3_clear_bindings(stmt.get());
			bind_text(stmt.get(), 1, account_id);
			bind_text(stmt.get(), 2, f.folder_id);
			bind_text(stmt.get(), 3, f.display_name);
			bind_text(stmt.get(), 4, f.delimiter);
			sqlite3_bind_int(stmt.get(), 5, static_cast<int>(f.role));
			sqlite3_bind_int64(stmt.get(), 6, static_cast<sqlite3_int64>(f.total_count));
			sqlite3_bind_int64(stmt.get(), 7, static_cast<sqlite3_int64>(f.unread_count));
			sqlite3_bind_int64(stmt.get(), 8, static_cast<sqlite3_int64>(f.uid_validity));

			if (sqlite3_step(stmt.get()) != SQLITE_DONE)
			{
				Error err = last_sqlite_error("step upsert_folders");
				(void) exec_sql("ROLLBACK;");
				return err;
			}
		}

		return exec_sql("COMMIT;");
	}

	Result<std::vector<FolderRecord> > Storage::list_folders(std::string_view account_id)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!db_) return Error::make(BM_ERR_STORAGE, "Storage is not open");

		Stmt        stmt;
		const char *sql =
				"SELECT folder_id, display_name, delimiter, role, total_count, unread_count, uid_validity, last_synced_uid "
				"FROM folders WHERE account_id = ?1 ORDER BY role ASC, folder_id ASC;";
		if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
		{
			return last_sqlite_error("prepare list_folders");
		}
		bind_text(stmt.get(), 1, account_id);

		std::vector<FolderRecord> out;
		while (true)
		{
			int rc = sqlite3_step(stmt.get());
			if (rc == SQLITE_ROW)
			{
				FolderRecord rec;
				rec.folder_id    = col_text(stmt.get(), 0);
				rec.display_name = col_text(stmt.get(), 1);
				rec.delimiter    = col_text(stmt.get(), 2);
				rec.role         = static_cast<bm_folder_role_t>(
					sqlite3_column_int(stmt.get(), 3));
				rec.total_count = static_cast<uint32_t>(sqlite3_column_int64(
					stmt.get(),
					4));
				rec.unread_count = static_cast<uint32_t>(sqlite3_column_int64(
					stmt.get(),
					5));
				rec.uid_validity = static_cast<uint64_t>(sqlite3_column_int64(
					stmt.get(),
					6));
				rec.last_synced_uid = static_cast<uint64_t>(sqlite3_column_int64(
					stmt.get(),
					7));
				out.push_back(std::move(rec));
			}
			else if (rc == SQLITE_DONE)
			{
				break;
			}
			else
			{
				return last_sqlite_error("step list_folders");
			}
		}
		return out;
	}

	Result<std::optional<FolderRecord> > Storage::get_folder(
		std::string_view account_id,
		std::string_view folder_id)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!db_) return Error::make(BM_ERR_STORAGE, "Storage is not open");

		Stmt        stmt;
		const char *sql =
				"SELECT folder_id, display_name, delimiter, role, total_count, unread_count, uid_validity, last_synced_uid "
				"FROM folders WHERE account_id = ?1 AND folder_id = ?2;";
		if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
		{
			return last_sqlite_error("prepare get_folder");
		}
		bind_text(stmt.get(), 1, account_id);
		bind_text(stmt.get(), 2, folder_id);

		int rc = sqlite3_step(stmt.get());
		if (rc == SQLITE_ROW)
		{
			FolderRecord rec;
			rec.folder_id = col_text(stmt.get(), 0);
			rec.display_name = col_text(stmt.get(), 1);
			rec.delimiter = col_text(stmt.get(), 2);
			rec.role = static_cast<bm_folder_role_t>(sqlite3_column_int(stmt.get(), 3));
			rec.total_count = static_cast<uint32_t>(sqlite3_column_int64(stmt.get(), 4));
			rec.unread_count = static_cast<uint32_t>(sqlite3_column_int64(stmt.get(), 5));
			rec.uid_validity = static_cast<uint64_t>(sqlite3_column_int64(stmt.get(), 6));
			rec.last_synced_uid = static_cast<uint64_t>(sqlite3_column_int64(
				stmt.get(),
				7));
			return std::optional<FolderRecord>(std::move(rec));
		}
		if (rc == SQLITE_DONE)
		{
			return std::optional<FolderRecord>{};
		}
		return last_sqlite_error("step get_folder");
	}

	Result<void> Storage::update_folder_sync_state(
			std::string_view account_id,
			std::string_view folder_id,
			uint64_t         uid_validity,
			uint64_t         last_synced_uid
		)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!db_) return Error::make(BM_ERR_STORAGE, "Storage is not open");

		Stmt        stmt;
		const char *sql =
				"INSERT INTO folders(account_id, folder_id, display_name, uid_validity, last_synced_uid) "
				"VALUES(?1, ?2, ?2, ?3, ?4) "
				"ON CONFLICT(account_id, folder_id) DO UPDATE SET "
				"uid_validity = excluded.uid_validity, last_synced_uid = excluded.last_synced_uid;";
		if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
		{
			return last_sqlite_error("prepare update_folder_sync_state");
		}
		bind_text(stmt.get(), 1, account_id);
		bind_text(stmt.get(), 2, folder_id);
		sqlite3_bind_int64(stmt.get(), 3, static_cast<sqlite3_int64>(uid_validity));
		sqlite3_bind_int64(stmt.get(), 4, static_cast<sqlite3_int64>(last_synced_uid));

		if (sqlite3_step(stmt.get()) != SQLITE_DONE)
		{
			return last_sqlite_error("step update_folder_sync_state");
		}
		return {};
	}

	Result<void> Storage::upsert_message(
		std::string_view     account_id,
		std::string_view     folder_id,
		const MessageRecord &msg)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!db_) return Error::make(BM_ERR_STORAGE, "Storage is not open");

		// Ensure folder row exists for foreign key integrity
		{
			Stmt        fstmt;
			const char *fsql =
					"INSERT OR IGNORE INTO folders(account_id, folder_id, display_name) VALUES(?1, ?2, ?2);";
			if (sqlite3_prepare_v2(db_, fsql, -1, fstmt.put(), nullptr) == SQLITE_OK)
			{
				bind_text(fstmt.get(), 1, account_id);
				bind_text(fstmt.get(), 2, folder_id);
				sqlite3_step(fstmt.get());
			}
		}

		Stmt        stmt;
		const char *sql =
				"INSERT INTO messages("
				"account_id, folder_id, message_uid, message_id, thread_id, subject, snippet, "
				"from_name, from_email, to_json, cc_json, reply_to_json, date_ms, flags, size_bytes, "
				"has_attachments, body_plain, body_html, attachments_json, body_fetched"
				") VALUES(?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16,?17,?18,?19,?20) "
				"ON CONFLICT(account_id, folder_id, message_uid) DO UPDATE SET "
				"message_id = excluded.message_id, thread_id = excluded.thread_id, "
				"subject = excluded.subject, snippet = CASE WHEN excluded.snippet != '' THEN excluded.snippet ELSE messages.snippet END, "
				"from_name = excluded.from_name, from_email = excluded.from_email, "
				"to_json = excluded.to_json, cc_json = excluded.cc_json, reply_to_json = excluded.reply_to_json, "
				"date_ms = excluded.date_ms, flags = excluded.flags, size_bytes = excluded.size_bytes, "
				"has_attachments = excluded.has_attachments, "
				"body_plain = CASE WHEN excluded.body_fetched = 1 THEN excluded.body_plain ELSE messages.body_plain END, "
				"body_html = CASE WHEN excluded.body_fetched = 1 THEN excluded.body_html ELSE messages.body_html END, "
				"attachments_json = CASE WHEN excluded.body_fetched = 1 THEN excluded.attachments_json ELSE messages.attachments_json END, "
				"body_fetched = MAX(messages.body_fetched, excluded.body_fetched);";

		if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
		{
			return last_sqlite_error("prepare upsert_message");
		}

		std::string to_json       = serialize_addresses(msg.to);
		std::string cc_json       = serialize_addresses(msg.cc);
		std::string reply_to_json = serialize_addresses(msg.reply_to);
		std::string att_json      = serialize_attachments(msg.attachments);

		bind_text(stmt.get(), 1, account_id);
		bind_text(stmt.get(), 2, folder_id);
		bind_text(stmt.get(), 3, msg.message_uid);
		bind_text(stmt.get(), 4, msg.message_id);
		bind_text(stmt.get(), 5, msg.thread_id);
		bind_text(stmt.get(), 6, msg.subject);
		bind_text(stmt.get(), 7, msg.snippet);
		bind_text(stmt.get(), 8, msg.from.display_name);
		bind_text(stmt.get(), 9, msg.from.email);
		bind_text(stmt.get(), 10, to_json);
		bind_text(stmt.get(), 11, cc_json);
		bind_text(stmt.get(), 12, reply_to_json);
		sqlite3_bind_int64(stmt.get(), 13, msg.date_ms);
		sqlite3_bind_int64(stmt.get(), 14, static_cast<sqlite3_int64>(msg.flags));
		sqlite3_bind_int64(stmt.get(), 15, static_cast<sqlite3_int64>(msg.size_bytes));
		sqlite3_bind_int(stmt.get(), 16, msg.has_attachments ? 1 : 0);
		bind_text(stmt.get(), 17, msg.body_plain);
		bind_text(stmt.get(), 18, msg.body_html);
		bind_text(stmt.get(), 19, att_json);
		sqlite3_bind_int(stmt.get(), 20, msg.body_fetched ? 1 : 0);

		if (sqlite3_step(stmt.get()) != SQLITE_DONE)
		{
			return last_sqlite_error("step upsert_message");
		}
		return {};
	}

	Result<std::vector<MessageRecord> > Storage::query_messages(
			std::string_view account_id,
			std::string_view folder_id,
			std::string_view search_query,
			uint32_t         offset,
			uint32_t         limit
		)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!db_) return Error::make(BM_ERR_STORAGE, "Storage is not open");

		uint32_t effective_limit = limit > 0 ? limit : 50;
		Stmt     stmt;

		if (search_query.empty())
		{
			const char *sql =
					"SELECT message_uid, message_id, thread_id, subject, snippet, from_name, from_email, "
					"to_json, date_ms, flags, size_bytes, has_attachments "
					"FROM messages WHERE account_id = ?1 AND folder_id = ?2 "
					"ORDER BY date_ms DESC LIMIT ?3 OFFSET ?4;";
			if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
			{
				return last_sqlite_error("prepare query_messages");
			}
			bind_text(stmt.get(), 1, account_id);
			bind_text(stmt.get(), 2, folder_id);
			sqlite3_bind_int64(
				stmt.get(),
				3,
				static_cast<sqlite3_int64>(effective_limit));
			sqlite3_bind_int64(stmt.get(), 4, static_cast<sqlite3_int64>(offset));
		}
		else
		{
			const char *sql =
					"SELECT message_uid, message_id, thread_id, subject, snippet, from_name, from_email, "
					"to_json, date_ms, flags, size_bytes, has_attachments "
					"FROM messages WHERE account_id = ?1 AND folder_id = ?2 "
					"AND (subject LIKE ?3 OR snippet LIKE ?3 OR from_name LIKE ?3 OR from_email LIKE ?3) "
					"ORDER BY date_ms DESC LIMIT ?4 OFFSET ?5;";
			if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
			{
				return last_sqlite_error("prepare query_messages search");
			}
			std::string like_pattern = "%" + std::string(search_query) + "%";
			bind_text(stmt.get(), 1, account_id);
			bind_text(stmt.get(), 2, folder_id);
			bind_text(stmt.get(), 3, like_pattern);
			sqlite3_bind_int64(
				stmt.get(),
				4,
				static_cast<sqlite3_int64>(effective_limit));
			sqlite3_bind_int64(stmt.get(), 5, static_cast<sqlite3_int64>(offset));
		}

		std::vector<MessageRecord> out;
		while (true)
		{
			int rc = sqlite3_step(stmt.get());
			if (rc == SQLITE_ROW)
			{
				MessageRecord rec;
				rec.account_id = std::string(account_id);
				rec.folder_id = std::string(folder_id);
				rec.message_uid = col_text(stmt.get(), 0);
				rec.message_id = col_text(stmt.get(), 1);
				rec.thread_id = col_text(stmt.get(), 2);
				rec.subject = col_text(stmt.get(), 3);
				rec.snippet = col_text(stmt.get(), 4);
				rec.from.display_name = col_text(stmt.get(), 5);
				rec.from.email = col_text(stmt.get(), 6);
				rec.to = deserialize_addresses(col_text(stmt.get(), 7));
				rec.date_ms = sqlite3_column_int64(stmt.get(), 8);
				rec.flags = static_cast<uint32_t>(sqlite3_column_int64(stmt.get(), 9));
				rec.size_bytes = static_cast<uint64_t>(sqlite3_column_int64(
					stmt.get(),
					10));
				rec.has_attachments = sqlite3_column_int(stmt.get(), 11) != 0;
				out.push_back(std::move(rec));
			}
			else if (rc == SQLITE_DONE)
			{
				break;
			}
			else
			{
				return last_sqlite_error("step query_messages");
			}
		}
		return out;
	}

	Result<std::vector<MessageRecord> > Storage::query_unified_messages(
			bm_folder_role_t role,
			std::string_view search_query,
			uint32_t         offset,
			uint32_t         limit
		)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!db_) return Error::make(BM_ERR_STORAGE, "Storage is not open");

		uint32_t effective_limit = limit > 0 ? limit : 50;
		Stmt     stmt;

		if (search_query.empty())
		{
			const char *sql =
					"SELECT m.account_id, m.folder_id, m.message_uid, m.message_id, m.thread_id, "
					"m.subject, m.snippet, m.from_name, m.from_email, m.to_json, m.date_ms, "
					"m.flags, m.size_bytes, m.has_attachments "
					"FROM messages m "
					"INNER JOIN folders f ON m.account_id = f.account_id AND m.folder_id = f.folder_id "
					"WHERE (f.role = ?1 OR (?1 = 1 AND UPPER(m.folder_id) = 'INBOX')) "
					"ORDER BY m.date_ms DESC LIMIT ?2 OFFSET ?3;";
			if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
			{
				return last_sqlite_error("prepare query_unified_messages");
			}
			sqlite3_bind_int(stmt.get(), 1, static_cast<int>(role));
			sqlite3_bind_int64(stmt.get(), 2, static_cast<sqlite3_int64>(effective_limit));
			sqlite3_bind_int64(stmt.get(), 3, static_cast<sqlite3_int64>(offset));
		}
		else
		{
			const char *sql =
					"SELECT m.account_id, m.folder_id, m.message_uid, m.message_id, m.thread_id, "
					"m.subject, m.snippet, m.from_name, m.from_email, m.to_json, m.date_ms, "
					"m.flags, m.size_bytes, m.has_attachments "
					"FROM messages m "
					"INNER JOIN folders f ON m.account_id = f.account_id AND m.folder_id = f.folder_id "
					"WHERE (f.role = ?1 OR (?1 = 1 AND UPPER(m.folder_id) = 'INBOX')) "
					"AND (m.subject LIKE ?2 OR m.snippet LIKE ?2 OR m.from_name LIKE ?2 OR m.from_email LIKE ?2) "
					"ORDER BY m.date_ms DESC LIMIT ?3 OFFSET ?4;";
			if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
			{
				return last_sqlite_error("prepare query_unified_messages search");
			}
			std::string like_pattern = "%" + std::string(search_query) + "%";
			sqlite3_bind_int(stmt.get(), 1, static_cast<int>(role));
			bind_text(stmt.get(), 2, like_pattern);
			sqlite3_bind_int64(stmt.get(), 3, static_cast<sqlite3_int64>(effective_limit));
			sqlite3_bind_int64(stmt.get(), 4, static_cast<sqlite3_int64>(offset));
		}

		std::vector<MessageRecord> out;
		while (true)
		{
			int rc = sqlite3_step(stmt.get());
			if (rc == SQLITE_ROW)
			{
				MessageRecord rec;
				rec.account_id = col_text(stmt.get(), 0);
				rec.folder_id = col_text(stmt.get(), 1);
				rec.message_uid = col_text(stmt.get(), 2);
				rec.message_id = col_text(stmt.get(), 3);
				rec.thread_id = col_text(stmt.get(), 4);
				rec.subject = col_text(stmt.get(), 5);
				rec.snippet = col_text(stmt.get(), 6);
				rec.from.display_name = col_text(stmt.get(), 7);
				rec.from.email = col_text(stmt.get(), 8);
				rec.to = deserialize_addresses(col_text(stmt.get(), 9));
				rec.date_ms = sqlite3_column_int64(stmt.get(), 10);
				rec.flags = static_cast<uint32_t>(sqlite3_column_int64(stmt.get(), 11));
				rec.size_bytes = static_cast<uint64_t>(sqlite3_column_int64(stmt.get(), 12));
				rec.has_attachments = sqlite3_column_int(stmt.get(), 13) != 0;
				out.push_back(std::move(rec));
			}
			else if (rc == SQLITE_DONE)
			{
				break;
			}
			else
			{
				return last_sqlite_error("step query_unified_messages");
			}
		}
		return out;
	}

	Result<std::optional<MessageRecord> > Storage::get_message(
			std::string_view account_id,
			std::string_view folder_id,
			std::string_view message_uid
		)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!db_) return Error::make(BM_ERR_STORAGE, "Storage is not open");

		Stmt        stmt;
		const char *sql =
				"SELECT message_uid, message_id, thread_id, subject, snippet, from_name, from_email, "
				"to_json, cc_json, reply_to_json, date_ms, flags, size_bytes, has_attachments, "
				"body_plain, body_html, attachments_json, body_fetched "
				"FROM messages WHERE account_id = ?1 AND folder_id = ?2 AND message_uid = ?3;";
		if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
		{
			return last_sqlite_error("prepare get_message");
		}
		bind_text(stmt.get(), 1, account_id);
		bind_text(stmt.get(), 2, folder_id);
		bind_text(stmt.get(), 3, message_uid);

		int rc = sqlite3_step(stmt.get());
		if (rc == SQLITE_ROW)
		{
			MessageRecord rec;
			rec.account_id = std::string(account_id);
			rec.folder_id = std::string(folder_id);
			rec.message_uid = col_text(stmt.get(), 0);
			rec.message_id = col_text(stmt.get(), 1);
			rec.thread_id = col_text(stmt.get(), 2);
			rec.subject = col_text(stmt.get(), 3);
			rec.snippet = col_text(stmt.get(), 4);
			rec.from.display_name = col_text(stmt.get(), 5);
			rec.from.email = col_text(stmt.get(), 6);
			rec.to = deserialize_addresses(col_text(stmt.get(), 7));
			rec.cc = deserialize_addresses(col_text(stmt.get(), 8));
			rec.reply_to = deserialize_addresses(col_text(stmt.get(), 9));
			rec.date_ms = sqlite3_column_int64(stmt.get(), 10);
			rec.flags = static_cast<uint32_t>(sqlite3_column_int64(stmt.get(), 11));
			rec.size_bytes = static_cast<uint64_t>(sqlite3_column_int64(stmt.get(), 12));
			rec.has_attachments = sqlite3_column_int(stmt.get(), 13) != 0;
			rec.body_plain = col_text(stmt.get(), 14);
			rec.body_html = col_text(stmt.get(), 15);
			rec.attachments = deserialize_attachments(col_text(stmt.get(), 16));
			rec.body_fetched = sqlite3_column_int(stmt.get(), 17) != 0;
			return std::optional<MessageRecord>(std::move(rec));
		}
		if (rc == SQLITE_DONE)
		{
			return std::optional<MessageRecord>{};
		}
		return last_sqlite_error("step get_message");
	}

	Result<void> Storage::update_message_flags(
			std::string_view                account_id,
			std::string_view                folder_id,
			const std::vector<std::string> &uids,
			uint32_t                        add_flags,
			uint32_t                        remove_flags
		)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!db_) return Error::make(BM_ERR_STORAGE, "Storage is not open");

		Stmt        stmt;
		const char *sql =
				"UPDATE messages SET flags = (flags | ?1) & (~?2) "
				"WHERE account_id = ?3 AND folder_id = ?4 AND message_uid = ?5;";
		if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
		{
			return last_sqlite_error("prepare update_message_flags");
		}

		for (const auto &uid: uids)
		{
			sqlite3_reset(stmt.get());
			sqlite3_clear_bindings(stmt.get());
			sqlite3_bind_int64(stmt.get(), 1, static_cast<sqlite3_int64>(add_flags));
			sqlite3_bind_int64(stmt.get(), 2, static_cast<sqlite3_int64>(remove_flags));
			bind_text(stmt.get(), 3, account_id);
			bind_text(stmt.get(), 4, folder_id);
			bind_text(stmt.get(), 5, uid);
			if (sqlite3_step(stmt.get()) != SQLITE_DONE)
			{
				return last_sqlite_error("step update_message_flags");
			}
		}
		return {};
	}

	Result<void> Storage::delete_messages(
			std::string_view                account_id,
			std::string_view                folder_id,
			const std::vector<std::string> &uids
		)
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (!db_) return Error::make(BM_ERR_STORAGE, "Storage is not open");

		Stmt        stmt;
		const char *sql =
				"DELETE FROM messages WHERE account_id = ?1 AND folder_id = ?2 AND message_uid = ?3;";
		if (sqlite3_prepare_v2(db_, sql, -1, stmt.put(), nullptr) != SQLITE_OK)
		{
			return last_sqlite_error("prepare delete_messages");
		}
		for (const auto &uid: uids)
		{
			sqlite3_reset(stmt.get());
			sqlite3_clear_bindings(stmt.get());
			bind_text(stmt.get(), 1, account_id);
			bind_text(stmt.get(), 2, folder_id);
			bind_text(stmt.get(), 3, uid);
			if (sqlite3_step(stmt.get()) != SQLITE_DONE)
			{
				return last_sqlite_error("step delete_messages");
			}
		}
		return {};
	}
} // namespace bm
