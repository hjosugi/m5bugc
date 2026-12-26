from typing import Literal
from mcp.server.fastmcp import FastMCP
from guide import preview

server = FastMCP("BugC offline preview")

@server.tool()
def bugc_preview(action: Literal["come","stop"], rule: Literal["stop","report","left","right"]="stop",
                 scene: Literal["clear","near","lost","blocked","right_clear","left_clear","unknown","stale"]="blocked") -> dict:
    """架空の場面で BugC の動作案を確認。実機への送信も実機の停止もできない。
    come は目印に接近する案。rule は障害物時の停止・通知・左右の旋回方針。
    scene は模擬観測。blocked は前方障害物、right_clear は右への旋回空間も確認済み。
    """
    return preview(action,rule,scene)

if __name__ == "__main__":
    server.run(transport="stdio")
