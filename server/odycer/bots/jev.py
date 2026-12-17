"""Typed judgements over fictional cues and anonymous game observations."""
import http.client
import json
import os
import re

DEFAULT_CONFIG = {
    "enabled": True,
    "provider": "jev-typesafe",
    "model": "jev-latest",
    "api_key_env": "TYPESAFE_API_KEY",
    "endpoint_host": "api.typesafe.ai",
    "endpoint_path": "/v1/systemone",
    "timeout_seconds": 5,
    "confidence_threshold": 0.85,
    "max_bots": 2,
}


def parse_addon_config(raw=None):
    """Parse BS_LLM_BOTS_ADDON (pipe-delimited v1 format) or return default Jev settings.

    API keys are never stored in addon manifests; only the environment variable name
    (api_key_env) is configured so each operator supplies their own credentials locally.
    """
    if raw is None:
        raw = os.environ.get("BS_LLM_BOTS_ADDON", "")
    raw = raw.strip()
    if not raw:
        return dict(DEFAULT_CONFIG)
    parts = raw.split("|")
    if len(parts) != 10 or parts[0] != "1":
        raise ValueError("Invalid BS_LLM_BOTS_ADDON format")
    enabled_str, provider, model, key_env, host, path, timeout_s, pct_s, max_s = parts[1:]
    if enabled_str not in ("0", "1"):
        raise ValueError("Invalid enabled flag in BS_LLM_BOTS_ADDON")
    if provider not in ("jev-typesafe", "openai-compatible", "local-offline"):
        raise ValueError("Unsupported LLM bot provider")
    if not re.fullmatch(r"[a-zA-Z0-9._:/-]{1,64}", model):
        raise ValueError("Invalid LLM bot model")
    if key_env and not re.fullmatch(r"[A-Z][A-Z0-9_]{1,63}", key_env):
        raise ValueError("Invalid api_key_env variable name")
    if host and not re.fullmatch(r"[a-zA-Z0-9.-]{1,120}(?::[0-9]{1,5})?", host):
        raise ValueError("Invalid endpoint_host")
    if path and not re.fullmatch(r"/[a-zA-Z0-9._/-]{0,127}", path):
        raise ValueError("Invalid endpoint_path")
    if not (timeout_s.isdigit() and pct_s.isdigit() and max_s.isdigit()):
        raise ValueError("Invalid numeric limits in BS_LLM_BOTS_ADDON")
    timeout, pct, max_bots = int(timeout_s), int(pct_s), int(max_s)
    if not (1 <= timeout <= 30 and 50 <= pct <= 99 and 1 <= max_bots <= 8):
        raise ValueError("Out-of-bounds limits in BS_LLM_BOTS_ADDON")
    return {
        "enabled": enabled_str == "1",
        "provider": provider,
        "model": model,
        "api_key_env": key_env,
        "endpoint_host": host or DEFAULT_CONFIG["endpoint_host"],
        "endpoint_path": path or DEFAULT_CONFIG["endpoint_path"],
        "timeout_seconds": timeout,
        "confidence_threshold": pct / 100.0,
        "max_bots": max_bots,
    }

CUES = (
    "Je ne peux plus avancer seule, rejoins-moi au gué !",
    "Je vois la tour. Tout va bien, je continue.",
    "Il y a quelque chose derrière la brume…",
)
QUESTION = {
    "type": "choice",
    "instructions": "Does the scout's message explicitly request immediate support?",
    "criteria": {"help": "Explicit request for help now",
                 "clear": "Explicitly safe, proceeding alone",
                 "uncertain": "Neither is clear"},
}


def ask(index):
    return query(CUES[index], QUESTION)


FORMATION = {
    "type": "choice",
    "instructions": "Does the companion want immediate cover, close formation or scouting ahead? Infer the meaning of the fictional field report in context.",
    "criteria": {"cover": "Urgent danger or explicit plea for protection",
                 "close": "Caution, uncertainty or staying together",
                 "scout": "Clear invitation to range ahead and explore"},
}


def formation(report, hurt, enemies, together, config=None):
    cfg = config if config is not None else parse_addon_config()
    if not cfg["enabled"] or cfg["provider"] == "local-offline":
        return dict(source="local", signal="cover" if hurt else "close")
    state = {"report": report, "ally_wounded": hurt, "nearby_threats": enemies,
             "together": together}
    threshold = min(cfg["confidence_threshold"], 0.80) if config is None and not os.environ.get("BS_LLM_BOTS_ADDON") else cfg["confidence_threshold"]
    try:
        answer = query(json.dumps(state, ensure_ascii=False), FORMATION, config=cfg)
        choice, score = answer["choice"], answer["confidence"]
        if (answer["type"] != "choice" or choice not in FORMATION["criteria"]
                or type(score) not in (int, float) or not 0 <= score <= 1):
            raise ValueError
        return dict(source=cfg["provider"].split("-")[0], signal=choice if score >= threshold else "close",
                    confidence=score, raw=choice)
    except (OSError, http.client.HTTPException, KeyError, TypeError, ValueError):
        return dict(source="unavailable", signal="close")


def _connection(host, timeout):
    hostname = host.split(":", 1)[0].lower()
    if hostname in ("127.0.0.1", "localhost"):
        return http.client.HTTPConnection(host, timeout=timeout)
    return http.client.HTTPSConnection(host, timeout=timeout)


def query(state, question, config=None):
    cfg = config if config is not None else parse_addon_config()
    if not cfg["enabled"] or cfg["provider"] == "local-offline":
        raise OSError("LLM bot provider disabled or offline")
    headers = {"Content-Type": "application/json"}
    if cfg["api_key_env"]:
        headers["Authorization"] = "Bearer " + os.environ[cfg["api_key_env"]]

    if cfg["provider"] == "jev-typesafe":
        payload = {"model": cfg["model"], "state": state,
                   "questions": {"signal": question}}
        conn = _connection(cfg["endpoint_host"], cfg["timeout_seconds"])
        try:
            conn.request("POST", cfg["endpoint_path"], json.dumps(payload), headers)
            response = conn.getresponse()
            if response.status != 200:
                raise OSError("Jev unavailable")
            return json.load(response)["answers"]["signal"]
        finally:
            conn.close()

    if cfg["provider"] == "openai-compatible":
        choices = sorted(question["criteria"].keys())
        prompt = (
            f"{question['instructions']}\n"
            f"Valid choices: {', '.join(choices)}.\n"
            f"Criteria: {json.dumps(question['criteria'], ensure_ascii=False)}\n"
            f"State: {state}\n"
            'Respond with JSON only: {"choice": "<one valid choice>", "confidence": 0.0..1.0}'
        )
        payload = {
            "model": cfg["model"],
            "temperature": 0,
            "response_format": {"type": "json_object"},
            "messages": [
                {"role": "system", "content": "Return strict JSON with choice and confidence."},
                {"role": "user", "content": prompt},
            ],
        }
        conn = _connection(cfg["endpoint_host"], cfg["timeout_seconds"])
        try:
            conn.request("POST", cfg["endpoint_path"], json.dumps(payload), headers)
            response = conn.getresponse()
            if response.status != 200:
                raise OSError("OpenAI-compatible provider unavailable")
            body = json.load(response)
            content = body["choices"][0]["message"]["content"]
            parsed = json.loads(content)
            return {
                "type": "choice",
                "choice": parsed["choice"],
                "confidence": parsed["confidence"],
            }
        finally:
            conn.close()

    raise ValueError("Unsupported LLM bot provider")


def interpret(index, provider=None, config=None):
    if provider is None:
        return "local", ("help", "clear", "uncertain")[index]
    cfg = config if config is not None else parse_addon_config()
    if not cfg["enabled"] or cfg["provider"] == "local-offline":
        return "local", ("help", "clear", "uncertain")[index]
    try:
        answer = provider(index)
        score = answer["confidence"]
        choice = answer["choice"]
        if (answer["type"] != "choice" or choice not in QUESTION["criteria"]
                or type(score) not in (int, float) or not 0 <= score <= 1):
            raise ValueError
        return cfg["provider"].split("-")[0], choice if score >= cfg["confidence_threshold"] else "uncertain"
    except (OSError, http.client.HTTPException, KeyError, TypeError, ValueError):
        return "unavailable", "uncertain"

