CREATE TABLE projects (
    id uuid PRIMARY KEY,
    owner_id uuid NOT NULL,
    title text NOT NULL,
    head_revision bigint NOT NULL CHECK (head_revision > 0),
    head_etag uuid NOT NULL,
    updated_at timestamptz NOT NULL DEFAULT now(),
    deleted_at timestamptz
);
CREATE INDEX projects_owner_updated ON projects (owner_id, updated_at DESC, id);

CREATE TABLE project_versions (
    project_id uuid NOT NULL REFERENCES projects(id),
    revision bigint NOT NULL CHECK (revision > 0),
    version_id uuid NOT NULL UNIQUE,
    base_revision bigint,
    title text NOT NULL,
    content bytea NOT NULL,
    sha256 text NOT NULL CHECK (sha256 ~ '^[0-9a-f]{64}$'),
    size_bytes integer NOT NULL CHECK (size_bytes = octet_length(content)
                                     AND size_bytes BETWEEN 1 AND 10485760),
    created_at timestamptz NOT NULL DEFAULT now(),
    PRIMARY KEY (project_id, revision)
);

CREATE TABLE sync_operations (
    owner_id uuid NOT NULL,
    idempotency_key uuid NOT NULL,
    project_id uuid NOT NULL,
    request_hash text NOT NULL CHECK (request_hash ~ '^[0-9a-f]{64}$'),
    result jsonb NOT NULL,
    PRIMARY KEY (owner_id, idempotency_key)
);
