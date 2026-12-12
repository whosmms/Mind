from pathlib import Path

import psycopg
from psycopg import sql

from .config import secret


def provision_role(db, name, password):
    if not db.execute("SELECT 1 FROM pg_roles WHERE rolname=%s", (name,)).fetchone():
        db.execute(sql.SQL("CREATE ROLE {} LOGIN").format(sql.Identifier(name)))
    db.execute(sql.SQL("ALTER ROLE {} PASSWORD {}").format(sql.Identifier(name), sql.Literal(password)))


def migrate():
    directory = Path(__file__).with_name("migrations")
    with psycopg.connect(secret("MIGRATION_DATABASE_URL")) as db, db.transaction():
        db.execute("SELECT pg_advisory_xact_lock(hashtextextended('lingya-course-migrations',0))")
        db.execute("CREATE TABLE IF NOT EXISTS lingya_migrations (name text PRIMARY KEY)")
        for file in sorted(directory.glob("*.sql")):
            if not db.execute("SELECT 1 FROM lingya_migrations WHERE name=%s", (file.name,)).fetchone():
                db.execute(file.read_text(encoding="utf-8"), prepare=False)
                db.execute("INSERT INTO lingya_migrations VALUES (%s)", (file.name,))
        db.execute("REVOKE CREATE ON SCHEMA public FROM PUBLIC")
        provision_role(db, "lingya_api", secret("API_DB_PASSWORD"))
        provision_role(db, "lingya_backup", secret("BACKUP_DB_PASSWORD"))
        db.execute("GRANT USAGE ON SCHEMA public TO lingya_api, lingya_backup")
        db.execute("GRANT SELECT,INSERT,UPDATE ON projects TO lingya_api")
        db.execute("GRANT SELECT,INSERT,DELETE ON project_versions TO lingya_api")
        db.execute("GRANT SELECT,INSERT ON sync_operations TO lingya_api")
        db.execute("GRANT SELECT ON ALL TABLES IN SCHEMA public TO lingya_backup")


if __name__ == "__main__":
    migrate()
