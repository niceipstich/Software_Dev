`timescale 1ns/1ps
module tb;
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

  // traffic: per (node,vc) one packet in flight at the injector
  int cred[16][4], left[16][4], len[16][4], dst[16][4], seqn[16][4];
  int rx_left[16][4], rx_idx[16][4], rx_src[16][4];
  int sent=0, got=0, flits=0, cyc=0, rr[16];
  bit stop=0, directed=1; int t0=-1, t_head=-1, t_tail=-1, dn=0;

  task clr();  for (int m=0;m<16;m++) l_v[m]=0;    endtask
  task clrc(); for (int m=0;m<16;m++) l_cr_v[m]=0; endtask

  initial begin
    clr(); clrc();
    foreach (cred[n,v]) begin cred[n][v]=4; left[n][v]=0; rx_left[n][v]=0; seqn[n][v]=0; end
    foreach (rr[n]) rr[n]=0;
    repeat (4) @(negedge clk); rst_n=1;
    // directed test: DMA node 1 -> DDR1 node 15, 5-flit packet, VC0
    for (int k=0;k<60;k++) begin
      clr();
      if (k<5 ) begin
        l_v[1]=1; l_vc[1]=0;
        l_fl[1]={k==4, k==0, 144'(k==0 ? 8'h33 : k)};
        if (k==0) t0=cyc;
      end
      @(posedge clk); #0.1; cyc++;
      clrc();
      for (int n=0;n<16;n++) if (ov[n][0]) begin
        if (n!=15) $fatal(1,"wrong node");
        if (t_head<0) t_head=cyc; if (ofl[n][0][W+1]) t_tail=cyc;
        l_cr_v[n]=1; l_cr_vc[n]=ovc[n][0];
      end
      @(negedge clk);
      // return credits seen on node 1 local input
    end
    $display("directed: head %0d cycles, tail %0d cycles", t_head-t0, t_tail-t0);
    rst_n=0; clr(); clrc(); repeat (4) @(negedge clk); rst_n=1; cyc=0;
    while (cyc<NCYC || got<sent) begin
      clr();
      for (int n=0;n<16;n++) begin
        bit done; done=0;
        for (int k=0;k<4;k++) begin
          int v; v=(rr[n]+k)%4;
          if (!done) begin
            if (left[n][v]==0 && cyc<NCYC && $urandom_range(0,9)<3) begin
              len[n][v]=$urandom_range(1,17); left[n][v]=len[n][v]; dst[n][v]=$urandom_range(0,15); sent++;
            end
            if (left[n][v]>0 && cred[n][v]>0) begin
              int idx; logic [W-1:0] p;
              idx=len[n][v]-left[n][v];
              p=0; p[3:0]=dst[n][v]%4; p[7:4]=dst[n][v]/4; p[11:8]=n; p[23:16]=len[n][v]; p[39:24]=idx;
              l_v[n]=1; l_vc[n]=v; l_fl[n]={left[n][v]==1, idx==0, p};
              left[n][v]--; cred[n][v]--; done=1; rr[n]=(v+1)%4;
            end
          end
        end
      end
      @(posedge clk); #0.1; cyc++;
      clrc();
      for (int n=0;n<16;n++) begin
        if (crov[n][0]) cred[n][crovc[n][0]]++;
        if (ov[n][0]) begin
          int v; logic [W+1:0] f; v=ovc[n][0]; f=ofl[n][0]; flits++;
          if (f[W]) begin
            if (rx_left[n][v]!=0) $fatal(1,"interleaved packets");
            if (f[3:0]!=n%4 || f[7:4]!=n/4) $fatal(1,"misrouted");
            rx_left[n][v]=f[23:16]; rx_idx[n][v]=0; rx_src[n][v]=f[11:8];
          end
          if (f[11:8]!=rx_src[n][v] || f[39:24]!=rx_idx[n][v]) $fatal(1,"flit order");
          rx_idx[n][v]++; rx_left[n][v]--;
          if (f[W+1]) begin if (rx_left[n][v]!=0) $fatal(1,"length"); got++; end
          l_cr_v[n]=1; l_cr_vc[n]=v;
        end
      end
      if (cyc>NCYC+20000) $fatal(1,"deadlock/drain timeout sent=%0d got=%0d",sent,got);
      @(negedge clk);
    end
    $display("random: packets sent=%0d received=%0d flits=%0d cycles=%0d PASS", sent, got, flits, cyc);
    $finish;
  end
endmodule
