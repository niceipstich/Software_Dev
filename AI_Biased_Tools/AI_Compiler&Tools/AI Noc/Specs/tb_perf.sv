`timescale 1ns/1ps
module tb_perf;
  localparam W=144, NCYC=20000;
  logic clk=0, rst_n=0; always #0.5 clk=~clk;
  wire [4:0] iv[16], ov[16], crov[16], criv[16];
  wire [4:0][1:0] ivc[16], ovc[16], crovc[16], crivc[16];
  wire [4:0][W+1:0] ifl[16], ofl[16];
  // NI side drive
  logic l_v[16]; logic [1:0] l_vc[16]; logic [W+1:0] l_fl[16];
  logic l_cr_v[16]; logic [1:0] l_cr_vc[16];

  genvar x,y;
  generate for (y=0;y<4;y++) begin:gy for (x=0;x<4;x++) begin:gx
    localparam n=y*4+x;
    noc_router #(.MYX(x),.MYY(y),.W(W)) r (.clk, .rst_n,
      .in_valid(iv[n]), .in_vc(ivc[n]), .in_flit(ifl[n]),
      .cr_out_valid(crov[n]), .cr_out_vc(crovc[n]),
      .out_valid(ov[n]), .out_vc(ovc[n]), .out_flit(ofl[n]),
      .cr_in_valid(criv[n]), .cr_in_vc(crivc[n]));
    assign iv[n][0]=l_v[n], ivc[n][0]=l_vc[n], ifl[n][0]=l_fl[n];
    assign criv[n][0]=l_cr_v[n], crivc[n][0]=l_cr_vc[n];
    `define LINK(P,Q,M) \
      assign iv[n][P]=ov[M][Q], ivc[n][P]=ovc[M][Q], ifl[n][P]=ofl[M][Q], criv[n][P]=crov[M][Q], crivc[n][P]=crovc[M][Q];
    `define TIE(P) assign iv[n][P]=0, ivc[n][P]=0, ifl[n][P]=0, criv[n][P]=0, crivc[n][P]=0;
    if (y<3) begin `LINK(1,3,n+4) end else begin `TIE(1) end
    if (x<3) begin `LINK(2,4,n+1) end else begin `TIE(2) end
    if (y>0) begin `LINK(3,1,n-4) end else begin `TIE(3) end
    if (x>0) begin `LINK(4,2,n-1) end else begin `TIE(4) end
  end end endgenerate

  int q[16][4][4096], qh[16][4], qt[16][4];
  int cred[16][4], idx[16][4], rr[16];
  int cyc=0, rate, n_pk=0, ejected=0; longint lat=0;
  localparam LEN=5, WARM=3000, MEAS=20000;
  initial begin
    if (!$value$plusargs("rate=%d", rate)) rate=10;  // flits/node/cycle in percent
    for (int n=0;n<16;n++) begin l_v[n]=0; l_cr_v[n]=0; rr[n]=0; for (int v=0;v<4;v++) begin cred[n][v]=4; idx[n][v]=0; qh[n][v]=0; qt[n][v]=0; end end
    repeat (4) @(negedge clk); rst_n=1;
    while (cyc<WARM+MEAS) begin
      for (int n=0;n<16;n++) begin
        bit done; int v;
        l_v[n]=0; done=0;
        if ($urandom_range(0,100*LEN-1) < rate) begin v=$urandom_range(0,3); begin q[n][v][qt[n][v]%4096]=cyc*16+$urandom_range(0,15); qt[n][v]++; end end
        for (int k=0;k<4;k++) begin
          v=(rr[n]+k)%4;
          if (!done && qt[n][v]>qh[n][v] && cred[n][v]>0) begin
            int e; logic [W-1:0] p;
            e=q[n][v][qh[n][v]%4096]; p=0; p[3:0]=e%4; p[7:4]=(e%16)/4; p[71:40]=e/16;
            l_v[n]=1; l_vc[n]=v; l_fl[n]={idx[n][v]==LEN-1, idx[n][v]==0, p};
            cred[n][v]--; done=1; rr[n]=(v+1)%4;
            if (idx[n][v]==LEN-1) begin idx[n][v]=0; qh[n][v]++; end else idx[n][v]++;
          end
        end
      end
      @(posedge clk); #0.1; cyc++;
      for (int n=0;n<16;n++) begin
        l_cr_v[n]=0;
        if (crov[n][0]) cred[n][crovc[n][0]]++;
        if (ov[n][0]) begin
          logic [W+1:0] f; f=ofl[n][0];
          if (cyc>WARM) ejected++;
          if (f[W+1] && f[71:40]>=WARM) begin lat+=cyc-f[71:40]; n_pk++; end
          l_cr_v[n]=1; l_cr_vc[n]=ovc[n][0];
        end
      end
      @(negedge clk);
    end
    $display("RESULT %0d %0.3f %0.1f %0d", rate, ejected/(16.0*MEAS), 1.0*lat/n_pk, n_pk);
    $finish;
  end
endmodule
