// 5-port wormhole VC router, XY routing, credit flow control.
// Ports: 0=Local 1=North(+y) 2=East(+x) 3=South 4=West
// flit = {tail, head, payload}.  Head payload[3:0]=dst_x, [7:4]=dst_y
module noc_router #(parameter MYX=0, MYY=0, W=144, DEPTH=4) (
  input  logic              clk, rst_n,
  input  logic [4:0]        in_valid,
  input  logic [4:0][1:0]   in_vc,
  input  logic [4:0][W+1:0] in_flit,
  output logic [4:0]        cr_out_valid,   // credit back to upstream
  output logic [4:0][1:0]   cr_out_vc,
  output logic [4:0]        out_valid,
  output logic [4:0][1:0]   out_vc,
  output logic [4:0][W+1:0] out_flit,
  input  logic [4:0]        cr_in_valid,    // credit from downstream
  input  logic [4:0][1:0]   cr_in_vc
);
  logic [W+1:0] fifo [5][4][DEPTH];
  logic [$clog2(DEPTH)-1:0] rp [5][4], wp [5][4];
  logic [2:0] cnt [5][4], credit [5][4];
  logic [2:0] route_q [5][4];               // route held from head to tail
  logic       own_v [5][4];                 // output VC locked by a packet
  logic [2:0] own_in [5][4];
  logic [1:0] vptr [5];                     // round-robin pointers
  logic [2:0] pptr [5];
  logic [2:0] hi_in [5], hi_out [5];        // anti-starvation counters

  function automatic logic [2:0] xy(input logic [3:0] dx, dy);
    if      (dx > MYX) return 3'd2;
    else if (dx < MYX) return 3'd4;
    else if (dy > MYY) return 3'd1;
    else if (dy < MYY) return 3'd3;
    else               return 3'd0;
  endfunction

  logic [W+1:0] front [5][4];
  logic [2:0]   req_o [5][4];
  logic         elig  [5][4];
  logic         s1_v [5];  logic [1:0] s1_vc [5]; logic [2:0] s1_o [5];
  logic         gnt_v [5]; logic [2:0] gnt_in [5]; // per output

  always_comb begin
    // RC: route computation and eligibility
    for (int i=0;i<5;i++) for (int v=0;v<4;v++) begin
      front[i][v] = fifo[i][v][rp[i][v]];
      req_o[i][v] = front[i][v][W] ? xy(front[i][v][3:0], front[i][v][7:4]) : route_q[i][v];
      elig[i][v]  = (cnt[i][v]!=0) && (credit[req_o[i][v]][v]!=0) &&
                    (front[i][v][W] ? !own_v[req_o[i][v]][v]
                                    : (own_v[req_o[i][v]][v] && own_in[req_o[i][v]][v]==i));
    end
    // SA stage 1: each input picks one VC (VC1/VC3 are high priority)
    for (int i=0;i<5;i++) begin
      logic low_first;
      low_first = (hi_in[i]==3'd7);
      s1_v[i]=0; s1_vc[i]=0; s1_o[i]=0;
      for (int pass=0;pass<2;pass++)
        for (int k=0;k<4;k++) begin
          logic [1:0] v;
          v = vptr[i] + k[1:0];
          if (!s1_v[i] && elig[i][v] && (v[0] == ((pass==0) ^ low_first))) begin
            s1_v[i]=1; s1_vc[i]=v; s1_o[i]=req_o[i][v];
          end
        end
    end
    // SA stage 2: each output picks one input
    for (int o=0;o<5;o++) begin
      logic low_first;
      low_first = (hi_out[o]==3'd7);
      gnt_v[o]=0; gnt_in[o]=0;
      for (int pass=0;pass<2;pass++)
        for (int k=0;k<5;k++) begin
          int i;
          i = (pptr[o]+k)%5;
          if (!gnt_v[o] && s1_v[i] && s1_o[i]==o && (s1_vc[i][0] == ((pass==0) ^ low_first))) begin
            gnt_v[o]=1; gnt_in[o]=i[2:0];
          end
        end
    end
  end

  always_ff @(posedge clk or negedge rst_n) begin
    if (!rst_n) begin
      for (int i=0;i<5;i++) begin
        vptr[i]<=0; pptr[i]<=0; hi_in[i]<=0; hi_out[i]<=0;
        for (int v=0;v<4;v++) begin
          rp[i][v]<=0; wp[i][v]<=0; cnt[i][v]<=0; credit[i][v]<=DEPTH;
          own_v[i][v]<=0; own_in[i][v]<=0; route_q[i][v]<=0;
        end
      end
      out_valid<=0; cr_out_valid<=0; out_vc<=0; cr_out_vc<=0; out_flit<=0;
    end else begin
      logic pop [5][4]; logic push [5][4]; logic spend [5][4];
      for (int i=0;i<5;i++) for (int v=0;v<4;v++) begin
        pop[i][v]=0; spend[i][v]=0;
        push[i][v] = in_valid[i] && in_vc[i]==v;
      end
      out_valid<=0; cr_out_valid<=0;
      // ST: crossbar traversal for the winners
      for (int o=0;o<5;o++) if (gnt_v[o]) begin
        int i; logic [1:0] v;
        i = gnt_in[o]; v = s1_vc[i];
        out_valid[o]<=1; out_vc[o]<=v; out_flit[o]<=front[i][v];
        cr_out_valid[i]<=1; cr_out_vc[i]<=v;
        pop[i][v]=1; spend[o][v]=1;
        route_q[i][v]<=o[2:0];
        own_v[o][v]  <= !front[i][v][W+1];     // tail releases the VC
        own_in[o][v] <= i[2:0];
        vptr[i] <= v + 2'd1;
        pptr[o] <= (i+1)%5;
        hi_in[i]  <= !v[0] ? 3'd0 : (hi_in[i]==3'd7  ? 3'd7 : hi_in[i]+3'd1);
        hi_out[o] <= !v[0] ? 3'd0 : (hi_out[o]==3'd7 ? 3'd7 : hi_out[o]+3'd1);
      end
      // BW: buffer write, FIFO pointers, credit counters
      for (int i=0;i<5;i++) for (int v=0;v<4;v++) begin
        if (push[i][v]) begin fifo[i][v][wp[i][v]] <= in_flit[i]; wp[i][v] <= wp[i][v]+1'b1; end
        if (pop[i][v]) rp[i][v] <= rp[i][v]+1'b1;
        cnt[i][v]    <= cnt[i][v] + push[i][v] - pop[i][v];
        credit[i][v] <= credit[i][v] + (cr_in_valid[i] && cr_in_vc[i]==v) - spend[i][v];
      end
    end
  end

  // synthesis translate_off
  always @(posedge clk) if (rst_n)
    for (int i=0;i<5;i++) if (in_valid[i])
      assert (cnt[i][in_vc[i]] < DEPTH) else $fatal(1, "buffer overflow");
  // synthesis translate_on
endmodule
