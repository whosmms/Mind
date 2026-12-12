import re
from uuid import UUID

import jwt
from fastapi import HTTPException, Request

SUPABASE_ORIGIN = re.compile(r"https://[a-z0-9]{20}\.supabase\.co")


class SupabaseAuth:
    def __init__(self, origin: str, audience: str, legacy_secret: str | None = None):
        origin = origin.rstrip("/")
        if not SUPABASE_ORIGIN.fullmatch(origin):
            raise ValueError("SUPABASE_URL 必须是官方项目 HTTPS 源站")
        self.issuer = origin + "/auth/v1"
        self.audience = audience
        self.legacy_secret = legacy_secret
        self.keys = jwt.PyJWKClient(self.issuer + "/.well-known/jwks.json", timeout=5)

    def __call__(self, request: Request) -> UUID:
        scheme, _, token = request.headers.get("authorization", "").partition(" ")
        if scheme.lower() != "bearer" or not token or len(token) > 16384:
            raise HTTPException(401, "需要访问令牌", headers={"WWW-Authenticate": "Bearer"})
        try:
            alg = jwt.get_unverified_header(token).get("alg")
            if alg == "HS256" and self.legacy_secret:
                key = self.legacy_secret
            elif alg in ("ES256", "RS256"):
                key = self.keys.get_signing_key_from_jwt(token).key
            else:
                raise jwt.InvalidAlgorithmError()
            claims = jwt.decode(token, key, algorithms=[alg], issuer=self.issuer,
                                audience=self.audience, options={"require": ["exp", "iat", "sub"]})
            if claims.get("role") != "authenticated":
                raise jwt.InvalidTokenError()
            subject = UUID(claims["sub"])
            if not subject.int:
                raise ValueError()
            return subject
        except jwt.PyJWKClientConnectionError as exc:
            raise HTTPException(503, "无法取得认证服务签名公钥") from exc
        except (jwt.PyJWTError, ValueError, TypeError) as exc:
            raise HTTPException(401, "访问令牌无效", headers={"WWW-Authenticate": "Bearer"}) from exc
