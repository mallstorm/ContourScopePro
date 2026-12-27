from pathlib import Path
import hashlib, subprocess, sys
EXPECTED = "62a861a043fadb69ee375464efb17e94099f8f76"
PATCHES = {
  "lib/init.c": [
    [
      "#include \"compat.h\"",
      "#include \"compat.h\"\n#ifdef _WIN32\n#include <windows.h>\n#include <bcrypt.h>\n#endif"
    ],
    [
      "        uint8_t *p = buf;\n\n#if defined(HAVE_ARC4RANDOM_BUF)",
      "        uint8_t *p = buf;\n#ifdef _WIN32\n        /* Contour: Windows system CSPRNG, never fall back to rand(). */\n        while (len) {\n                ULONG count = len > 0x7fffffffU ? 0x7fffffffU : (ULONG)len;\n                if (BCryptGenRandom(NULL, p, count, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)\n                        return -1;\n                p += count;\n                len -= count;\n        }\n        return 0;\n#elif defined(HAVE_ARC4RANDOM_BUF)"
    ],
    [
      "        smb2_random_bytes(smb2->client_challenge,\n                          sizeof(smb2->client_challenge));\n        smb2_random_bytes(smb2->salt, sizeof(smb2->salt));\n        smb2_random_bytes(smb2->client_guid, sizeof(smb2->client_guid));",
      "        if (smb2_random_bytes(smb2->client_challenge,\n                              sizeof(smb2->client_challenge)) ||\n            smb2_random_bytes(smb2->salt, sizeof(smb2->salt)) ||\n            smb2_random_bytes(smb2->client_guid, sizeof(smb2->client_guid))) {\n                smb2_destroy_context(smb2);\n                return NULL;\n        }"
    ],
    [
      "void smb2_set_password_from_file(struct smb2_context *smb2)\n{\n#if !defined(_XBOX)",
      "void smb2_set_password_from_file(struct smb2_context *smb2)\n{\n#if !defined(_WIN32) && !defined(_XBOX)"
    ],
    [
      "        free(discard_const(smb2->password));\n        free(discard_const(smb2->domain));",
      "        smb2_set_password(smb2, NULL);\n        free(discard_const(smb2->domain));"
    ],
    [
      "        if (smb2->password) {\n                free(discard_const(smb2->password));\n                smb2->password = NULL;\n        }",
      "        if (smb2->password) {\n                volatile char *old = discard_const(smb2->password);\n                size_t len = strlen(smb2->password);\n                while (len--) *old++ = 0;\n                free(discard_const(smb2->password));\n                smb2->password = NULL;\n        }"
    ],
    [
      "        srandom((unsigned)time(NULL) ^ getpid() ^ (unsigned)(uintptr_t)smb2);",
      "\n#ifndef _WIN32\n        srandom((unsigned)time(NULL) ^ getpid() ^ (unsigned)(uintptr_t)smb2);\n#endif"
    ],
    [
      "struct smb2_context *smb2_init_context(void)\n{",
      "/* Contour: identify the replaceable hardened ABI, independent of file hash. */\nint contour_smb2_hardened_abi(void) { return 1; }\n\nstruct smb2_context *smb2_init_context(void)\n{"
    ]
  ],
  "lib/smb3-seal.c": [
    [
      "        smb2_random_bytes(&pdu->crypt[20], SMB3_GCM(smb2) ? 12 : 11);",
      "        if (smb2_random_bytes(&pdu->crypt[20], SMB3_GCM(smb2) ? 12 : 11)) {\n                smb2_set_error(smb2, \"System CSPRNG unavailable\");\n                free(pdu->crypt);\n                pdu->crypt = NULL;\n                return -1;\n        }"
    ]
  ],
  "lib/ntlmssp.c": [
    [
      "        smb2_random_bytes(auth_data->server_challenge,\n                          sizeof(auth_data->server_challenge));",
      "        if (smb2_random_bytes(auth_data->server_challenge,\n                              sizeof(auth_data->server_challenge))) {\n                smb2_set_error(smb2, \"System CSPRNG unavailable\");\n                return -1;\n        }"
    ]
  ],
  "lib/libsmb2.c": [
    [
      "        if (smb2->seal_requested != SMB2_SEAL_NONE &&\n            (rep->session_flags & SMB2_SESSION_FLAG_IS_ENCRYPT_DATA)) {",
      "        if (!rep || (rep->session_flags & (SMB2_SESSION_FLAG_IS_GUEST | SMB2_SESSION_FLAG_IS_NULL))) {\n                smb2_close_context(smb2);\n                smb2_set_error(smb2, \"Guest or anonymous SMB session refused\");\n                c_data->cb(smb2, -EACCES, NULL, c_data->cb_data);\n                free_c_data(smb2, c_data);\n                return;\n        }\n        if (smb2->seal_requested != SMB2_SEAL_NONE &&\n            (rep->session_flags & SMB2_SESSION_FLAG_IS_ENCRYPT_DATA)) {"
    ],
    [
      "                if (smb2->sign && have_valid_session_key == 0) {",
      "                if ((smb2->sign || smb2->seal) && have_valid_session_key == 0) {"
    ],
    [
      "        struct connect_data *c_data = private_data;\n\n        if (status != SMB2_STATUS_SUCCESS) {\n                smb2_close_context(smb2);\n                smb2_set_nterror(smb2, status, \"Tree Connect failed",
      "        struct connect_data *c_data = private_data;\n        struct smb2_tree_connect_reply *rep = command_data;\n\n        if (status == SMB2_STATUS_SUCCESS &&\n            (!rep || rep->share_type != SMB2_SHARE_TYPE_DISK ||\n             (rep->share_flags & (SMB2_SHAREFLAG_DFS | SMB2_SHAREFLAG_DFS_ROOT)) ||\n             (rep->capabilities & SMB2_SHARE_CAP_DFS))) {\n                smb2_close_context(smb2);\n                smb2_set_error(smb2, \"Only direct disk shares are allowed; DFS refused\");\n                c_data->cb(smb2, -EACCES, NULL, c_data->cb_data);\n                free_c_data(smb2, c_data);\n                return;\n        }\n        if (status != SMB2_STATUS_SUCCESS) {\n                smb2_close_context(smb2);\n                smb2_set_nterror(smb2, status, \"Tree Connect failed"
    ],
    [
      "                ent = calloc(1, sizeof(struct smb2_dirent_internal));",
      "                if (++dir->contour_entries > 4096) {\n                        smb2_set_error(smb2, \"Contour directory exceeds 4096 entries\");\n                        return -E2BIG;\n                }\n                ent = calloc(1, sizeof(struct smb2_dirent_internal));"
    ],
    [
      "        req.create_options = SMB2_FILE_DIRECTORY_FILE;\n        req.name = path;",
      "        req.create_options = SMB2_FILE_DIRECTORY_FILE | SMB2_FILE_OPEN_REPARSE_POINT;\n        req.name = path;"
    ],
    [
      "        memcpy(dir->file_id, rep->file_id, SMB2_FD_SIZE);\n\n        memset(&req, 0, sizeof(struct smb2_query_directory_request));",
      "        if (!rep || (rep->file_attributes & SMB2_FILE_ATTRIBUTE_REPARSE_POINT)) {\n                smb2_set_error(smb2, \"Reparse directory refused\");\n                dir->cb(smb2, -EACCES, NULL, dir->cb_data);\n                free_smb2dir(smb2, dir);\n                return;\n        }\n        memcpy(dir->file_id, rep->file_id, SMB2_FD_SIZE);\n\n        memset(&req, 0, sizeof(struct smb2_query_directory_request));"
    ],
    [
      "if (smb2->session_key == NULL || memcmp(smb2->session_key, zero_key, SMB2_KEY_SIZE) == 0) {",
      "if (smb2->session_key == NULL || smb2->session_key_size < SMB2_KEY_SIZE || memcmp(smb2->session_key, zero_key, SMB2_KEY_SIZE) == 0) {"
    ],
    [
      "        req->share_access = SMB2_FILE_SHARE_READ | SMB2_FILE_SHARE_WRITE;\n        req->create_disposition = create_disposition;\n        req->create_options = create_options;",
      "        req->share_access = ((flags & O_ACCMODE) == O_RDONLY) ? SMB2_FILE_SHARE_READ : (SMB2_FILE_SHARE_READ | SMB2_FILE_SHARE_WRITE);\n        req->create_disposition = create_disposition;\n        req->create_options = create_options | SMB2_FILE_OPEN_REPARSE_POINT;"
    ],
    [
      "        if (status == SMB2_STATUS_STOPPED_ON_SYMLINK && fh->path) {\n                char *target;\n\n                if (fh->symlink_hops >= SMB2_MAX_SYMLINK_HOPS) {\n                        smb2_set_error(smb2, \"Too many levels of symbolic \"\n                                       \"links while opening %s\", fh->path);\n                        fh->cb(smb2, -ELOOP, NULL, fh->cb_data);\n                        free_smb2fh(smb2, fh);\n                        return;\n                }\n                target = symlink_error_target(smb2, fh->path, command_data);\n                if (target) {\n                        free(fh->path);\n                        fh->path = target;\n                        fh->symlink_hops++;\n                        if (open_retry(smb2, fh) == 0) {\n                                return;\n                        }\n                        fh->cb(smb2, -EIO, NULL, fh->cb_data);\n                        free_smb2fh(smb2, fh);\n                        return;\n                }\n                /*\n                 * We could not work out where the link went. Report that\n                 * rather than the bare STOPPED_ON_SYMLINK.\n                 */\n                fh->cb(smb2, -nterror_to_errno(status), NULL, fh->cb_data);\n                free_smb2fh(smb2, fh);\n                return;\n        }\n\n",
      "        if (status == SMB2_STATUS_STOPPED_ON_SYMLINK) {\n                smb2_set_error(smb2, \"Symbolic link traversal refused\");\n                fh->cb(smb2, -EACCES, NULL, fh->cb_data);\n                free_smb2fh(smb2, fh);\n                return;\n        }\n\n"
    ],
    [
      "        memcpy(fh->file_id, rep->file_id, SMB2_FD_SIZE);\n        fh->end_of_file = rep->end_of_file;",
      "        if (!rep || (rep->file_attributes & SMB2_FILE_ATTRIBUTE_REPARSE_POINT)) {\n                smb2_set_error(smb2, \"Reparse file refused\");\n                fh->cb(smb2, -EACCES, NULL, fh->cb_data);\n                free_smb2fh(smb2, fh);\n                return;\n        }\n        memcpy(fh->file_id, rep->file_id, SMB2_FD_SIZE);\n        fh->end_of_file = rep->end_of_file;"
    ],
    [
      "        if (smb2->user == NULL) {\n                smb2_set_error(smb2, \"smb2->user is NULL\");",
      "        if (smb2->user == NULL || !*smb2->user || (smb2->sec == SMB2_SEC_NTLMSSP && (!smb2->password || !*smb2->password))) {\n                smb2_set_error(smb2, \"Explicit SMB credentials required\");"
    ]
  ],
  "include/libsmb2-private.h": [
    [
      "        struct smb2_dirent_internal *current_entry;\n        int index;",
      "        struct smb2_dirent_internal *current_entry;\n        int index;\n        unsigned contour_entries;"
    ]
  ],
  "CMakeLists.txt": [
    [
      "list(APPEND CORE_LIBRARIES ws2_32.lib)",
      "list(APPEND CORE_LIBRARIES ws2_32.lib bcrypt.lib)"
    ],
    [
      "    cmake_minimum_required(VERSION 3.5)",
      "    cmake_minimum_required(VERSION 3.25)"
    ]
  ],
  "lib/libsmb2.syms": [
    [
      "smb2_win_to_timeval\nsmb2_write\nsmb2_write_async\n",
      "smb2_win_to_timeval\nsmb2_write\nsmb2_write_async\ncontour_smb2_hardened_abi\n"
    ]
  ]
}
HASHES = {
  "lib/init.c": [
    "f709abcb61150cf1a314cc401a53fea7b3525c7cb49457d14283975e7be86c4c",
    "aae2fa16a9f42b6c912dbf8eb51c89264de4a71a2697875469c58fb0058aded3"
  ],
  "lib/smb3-seal.c": [
    "411811259591ca0d17079fc8d3d682baee512ff7a312c22eb1cd45bc5b702a1f",
    "2f08f1002c0f68c794a593e0ef43c3a241fd956a1bc5e06ddfc7746505c3b0cc"
  ],
  "lib/ntlmssp.c": [
    "6cc69e72bac5dd15e4575aee7500ae35d75a9cad5fc20a560a2ab086786344a7",
    "7d75dc9e12c4305dee2066a363cd63188b76752f108a0f7c5ede443bc9e39811"
  ],
  "lib/libsmb2.c": [
    "3ccb0635584757e53d074a64e9992c945354d8fc110b570471336ed8357a3761",
    "09bd08f3265fea1a544cb12eaf061f80c352ea0bb5d050c6824dc1b1430d56be"
  ],
  "include/libsmb2-private.h": [
    "10ecb3d2d81a2ceb9d447f9c1f919fbe5b3b5be8b9faac375267fda2bfa7e540",
    "3a0e7d4fa699342eaa8b4f3dd830379b46794bd73ac0565e256f4da157e48ada"
  ],
  "CMakeLists.txt": [
    "b6cbca202912a42cf5d71f46648cec64341a123ca2fa082842da0a7681c71038",
    "348374d7f4e802c92f5e38fad9ffa5befa406f25185b73a7772c3ec11cd11f79"
  ],
  "lib/libsmb2.syms": [
    "9d5f7255cd73606fc0c5b2e3b2cb1002d4947d7e60fa67804a1f52e232b11bc8",
    "c5cc8f5e51b662bf66043162db71a91b07b19d41468ce17d2b4e4789582e5307"
  ]
}
def digest(data):
    return hashlib.sha256(data.encode("utf-8")).hexdigest()
def patch_tree(root):
    replacements = {}
    for rel, changes in PATCHES.items():
        path = root / rel
        data = path.read_text(encoding="utf-8")
        original, hardened = HASHES[rel]
        if digest(data) == hardened:
            continue
        if digest(data) != original:
            raise RuntimeError(f"Unexpected libsmb2 source: {rel}")
        for old, new in changes:
            if data.count(old) != 1:
                raise RuntimeError(f"Unexpected patch context: {rel}")
            data = data.replace(old, new, 1)
        if digest(data) != hardened:
            raise RuntimeError(f"Unexpected patched libsmb2 content: {rel}")
        replacements[path] = data
    for path, data in replacements.items():
        path.write_text(data, encoding="utf-8", newline="\n")
    return len(replacements)
if __name__ == "__main__":
    root = Path(sys.argv[1]).resolve()
    if subprocess.check_output(["git","-C",str(root),"rev-parse","HEAD"],text=True).strip() != EXPECTED:
        raise SystemExit("Incorrect libsmb2 source revision")
    print("Contour hardened libsmb2 files:", patch_tree(root))
