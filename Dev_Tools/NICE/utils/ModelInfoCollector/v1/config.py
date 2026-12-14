"""Load config.toml into a typed object (spec section 14)."""  # what this file does
import tomllib  # standard-library reader for TOML files
from pathlib import Path  # path handling that works on every OS
from pydantic import BaseModel  # typed settings with defaults


class ModelCfg(BaseModel):  # settings about the language model
    mode: str = "local"  # "local" (Ollama) or "sdk" (Claude Agent SDK)
    name: str = "qwen3"  # model tag; never hard-code a model elsewhere
    temperature: float = 0.0  # 0 gives the most repeatable answers
    max_turns: int = 15  # maximum model calls per agent run


class SecurityCfg(BaseModel):  # settings about what the model may see
    allow_snippets: bool = False  # False = RTL source never goes into a prompt


class RunCfg(BaseModel):  # settings about the run itself
    review_threshold: float = 0.8  # below this confidence an item needs a person
    cache_dir: str = ".nice_cache"  # where cached answers are stored
    policy_dir: str = "policy"  # where the policy text files live


class Config(BaseModel):  # the whole config file
    model: ModelCfg = ModelCfg()  # the [model] table
    security: SecurityCfg = SecurityCfg()  # the [security] table
    run: RunCfg = RunCfg()  # the [run] table


def load_config(path: str | Path) -> Config:  # read one config file
    with open(path, "rb") as fh:  # tomllib needs the file opened in binary mode
        data = tomllib.load(fh)  # parse the TOML text into a dict
    return Config.model_validate(data)  # check types and fill defaults
