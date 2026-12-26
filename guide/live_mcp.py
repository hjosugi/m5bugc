from typing import Literal
from mcp.server.fastmcp import FastMCP
from request import request

server = FastMCP("うりぼっと")


@server.tool()
def bugc_request(action: Literal["come", "stop", "status", "report", "left", "right"]) -> dict:
    """うりぼっとへの指示。明示的に頼まれた場合に限り come で目印1に近づく。stop で停止。
    status は状態。report, left, right は障害物のとき通知、左、右の方針。受付は到着を保証しない。
    """
    return request(action)


if __name__ == "__main__":
    server.run(transport="stdio")
