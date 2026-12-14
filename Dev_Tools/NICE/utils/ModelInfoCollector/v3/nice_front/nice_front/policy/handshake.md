A valid/ready handshake has three kinds of port. The sender drives valid and the data ports. The receiver drives ready. So valid and ready always have opposite directions as seen from one module.

A transfer happens on a clock edge where valid and ready are both high. Optional ports such as last, keep, strb, id, user and resp travel with the data and belong to the same interface.

A valid port with no ready port is a streaming interface without back-pressure. Group the valid and data ports and lower the confidence.